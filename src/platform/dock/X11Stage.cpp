/**
 * @file X11Stage.cpp
 * @brief The dock on an X server: a real one, or XWayland on a Wayland desktop without a layer shell.
 */
#include "boxes/Sheet.h"
#include "platform/dock/Stages.h"
#include "platform/dock/X11Desktop.h"

#include <QDeadlineTimer>
#include <QGuiApplication>
#include <QHash>
#include <QInputEvent>
#include <QWindow>

#include <algorithm>
#include <chrono>
#include <utility>

namespace hub
{

namespace
{

constexpr int MaxCorrections = 3;
constexpr auto WayBack = std::chrono::seconds(1);           // For the dock to be on the screen again.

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
        connect(m_desktop.get(), &X11Desktop::windowDealtWith, this, [this]
        {
            refresh();
            // GNOME puts a new window right below the one with the keyboard. When that is the desktop itself, it is below one of ours
            // that has stayed, too.
            const QList<Piece> now = pieces();
            if (losesNewWindows() && now.size() > 1 && now.first().window->isVisible()) { now.first().window->lower(); }
            if (std::exchange(m_askAgain, false) && !qGuiApp->focusWindow() && !m_askUntil.hasExpired()) { keepKeys(); }
        });
        connect(m_desktop.get(), &X11Desktop::outOfOrder, this, &X11Stage::putInOrder);
        connect(qGuiApp, &QGuiApplication::focusWindowChanged, this, &X11Stage::followFocus);
    }

    QRect freeArea(const QScreen& screen) const override { return m_desktop->freeArea(screen); }
    bool losesNewWindows() const override { return m_desktop->losesNewWindows(); }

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
        // A question of the page goes and comes with it.
        if (away) { for (const Dialog& one : QList(m_dialogs)) { if (one.window) { m_desktop->takeAway(*one.window); } } }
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
                m_stands[piece.window].corrections = MaxCorrections;
                piece.window->show();
                isNew = true;
                isLater = !newIsLowest;
            }
            else if (isLater) { piece.window->raise(); }    // Among our own only: a lower one has just been shown on top.
        }
        for (const Dialog& one : QList(m_dialogs)) { if (one.window) { m_desktop->bringBack(*one.window); } }
        // One that was open before is below what has just been shown and still holds it: nobody would see why nothing works.
        if (isNew) { raiseDialogs(); }
    }

    void giveKeys(QWidget& window, quint32 time) override
    {
        // While a question waits for its answer, nothing below it can be typed into.
        QWidget* const top = m_dialogs.isEmpty() ? nullptr : m_dialogs.last().window.get();
        QWidget& wants = top && qGuiApp->modalWindow() ? *top : window;
        if (time == 0 && !wants.isVisible())
        {
            // On its way back after a full screen of the page. One that comes back later, after another program's film, finds the
            // user somewhere else.
            m_askAgain = true;
            m_askUntil.setRemainingTime(WayBack);
            return;
        }
        m_askUntil = QDeadlineTimer(QDeadlineTimer::Forever);
        // GNOME's window manager does not hear a wish for a window it has not dealt with, nor one while it still deals with a
        // dialog that closes.
        m_askAgain = time == 0 && m_desktop->isNew(window);
        // It takes them away again as well, which would look as if the user had left.
        if (m_askAgain && !m_desktop->hearsNewWindows()) { return; }
        m_desktop->takeKeys(wants, time);
    }

    void openSheet(QWidget& dialog) override
    {
        QWidget* const over = keysWindow();
        if (!over || !over->isVisible()) { return; }
        m_dialogs.removeIf([&](const Dialog& one) { return !one.window || one.window == &dialog; });
        m_dialogs.append({ &dialog });
        dialog.windowHandle()->installEventFilter(this);    // Presses reach only the window.
        m_desktop->adoptDialog(dialog);
        // A page can ask at any time, and what the user types into another program at that moment must not go to it: it takes a
        // click first. What the user has asked for, for instance in the strip, may have the keyboard at once.
        const auto* const sheet = qobject_cast<const Sheet*>(&dialog);
        if (!qGuiApp->focusWindow() && (!sheet || sheet->isAskedByPage())) { m_desktop->comeQuietly(dialog); }
        // The window managers of MATE and Cinnamon take a window under a dialog from "all desktops" to one.
        if (dialog.parentWidget() && dialog.parentWidget()->window() == over) { m_desktop->proveAgain(*over); }
    }

    void screensChanged() override
    {
        if (m_desktop) { m_desktop->screensChanged(); }     // Not yet while the base is being made.
        for (Stand& stand : m_stands) { stand.isShownAnew = false; } // The window manager moves windows as well then.
    }

    void forget(const QWidget* window) override
    {
        m_adopted.removeIf([window](const QWidget* one) { return one == window; });
        m_scales.remove(window);
        m_stands.remove(window);
    }

    bool eventFilter(QObject* watched, QEvent* event) override
    {
        switch (event->type())
        {
        case QEvent::Hide:
            if (!event->spontaneous()) { dialogCloses(watched); }
            break;
        case QEvent::MouseButtonPress:
        case QEvent::TouchBegin:
            for (const Dialog& one : std::as_const(m_dialogs))
            {
                if (!one.window || watched != one.window->windowHandle() || qGuiApp->focusWindow() == watched) { continue; }
                m_desktop->takeKeys(*one.window, quint32(static_cast<const QInputEvent*>(event)->timestamp()));
                break;
            }
            break;
        case QEvent::Move:
        case QEvent::Resize: correct(watched); break;
        default: break;
        }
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

    struct Dialog
    {
        QPointer<QWidget> window;
        bool hasKeys = false;                               ///< When the keyboard last moved.
    };

    struct Stand
    {
        int corrections = 0;                                ///< How often it may still be put back since it was shown.
        QRect wanted;
        bool isShownAnew = false;                           ///< To get to that place.
    };

    void place(const Piece& piece)
    {
        QWidget& window = *piece.window;
        QScreen* const target = piece.spot.screen ? piece.spot.screen.get() : screen();
        // First the screen, then the place: a window that is moved to a screen with another scale ends up in its old place
        // otherwise (seen with Qt 6.10.2).
        if (window.screen() != target) { window.setScreen(target); }
        const QRect wanted = placeOf(piece);
        Stand& stand = m_stands[piece.window];
        if (std::exchange(stand.wanted, wanted) != wanted) { stand.isShownAnew = false; }
        // When the screen gets another scale, the size is the same in Qt's eyes and half of it on the screen, and Qt does not pass
        // on what is the same (seen with Qt 6.10.2 in GNOME 50).
        const double scale = target->devicePixelRatio();
        if (std::exchange(m_scales[&window], scale) != scale) { window.setGeometry(wanted.adjusted(0, 0, 0, 1)); }
        if (window.geometry() != wanted) { window.setGeometry(wanted); }
    }

    /** i3 gives a new window a place and a size of its own first, now and then after it has listed the window. Asked again only
     *  a few times: a window manager that insists has its way. Xfce's insists that a window which moves keeps away from the edge,
     *  but not one that is shown: so the window is shown anew, once each time it gets another place or the screens change. */
    void correct(const QObject* moved)
    {
        for (const Piece& piece : pieces())
        {
            const QRect wanted = placeOf(piece);
            if (piece.window != moved || !piece.window->isVisible() || piece.window->geometry() == wanted) { continue; }
            Stand& stand = m_stands[piece.window];
            if (stand.corrections > 0) { --stand.corrections; }
            else if (!stand.isShownAnew && !piece.window->isActiveWindow())
            {
                stand.isShownAnew = true;
                QMetaObject::invokeMethod(piece.window, &QWidget::hide, Qt::QueuedConnection);
            }
            else { continue; }
            QMetaObject::invokeMethod(this, &X11Stage::refresh, Qt::QueuedConnection);
        }
    }

    void followFocus(const QWindow* now)
    {
        // While nobody of ours has the keyboard, no window manager may hand it to the page or its question by itself.
        for (Dialog& one : m_dialogs)
        {
            if (!one.window || !one.window->isVisible()) { continue; }
            one.hasKeys = now && now == one.window->windowHandle();
            m_desktop->acceptKeys(*one.window, now != nullptr);
        }
        if (QWidget* const window = keysWindow(); window && window->isVisible()) { m_desktop->acceptKeys(*window, now != nullptr); }
    }

    void dialogCloses(const QObject* dialog)
    {
        const auto found = std::ranges::find_if(m_dialogs, [dialog](const Dialog& one) { return one.window == dialog; });
        if (found == m_dialogs.end()) { return; }
        const bool hadKeys = found->hasKeys;
        if (QWindow* const handle = found->window->windowHandle()) { handle->removeEventFilter(this); }
        m_desktop->forgetDialog(*found->window);
        m_dialogs.erase(found);
        QWidget* const over = keysWindow();
        if (!over || !over->isVisible()) { return; }
        m_desktop->proveAgain(*over);
        // i3 would give the keyboard to the strip, which does not want it, and then nobody has it.
        if (hadKeys) { giveKeys(*over, 0); }
    }

    std::unique_ptr<X11Desktop> m_desktop;
    QList<QWidget*> m_adopted;
    QHash<const QWidget*, double> m_scales;                 ///< The one each window was last placed with.
    QHash<const QWidget*, Stand> m_stands;
    QList<Dialog> m_dialogs;                                ///< Those above the page, the topmost last.
    bool m_askAgain = false;                                ///< For the keyboard, once the window manager has dealt with the page.
    QDeadlineTimer m_askUntil { QDeadlineTimer::Forever };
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
