/**
 * @file LayerStage.cpp
 * @brief The dock on a Wayland desktop with wlr-layer-shell: KDE Plasma, Sway, labwc, Wayfire and their kind.
 *
 * The desktop places the windows itself, in a corner and beside its panels, and says nothing about where that is. A place is
 * therefore a corner and a distance, and a window that changes its corner or its screen is put up anew.
 *
 * Every rule here was seen in a run with KWin 6.6, Sway 1.11, labwc 0.9 and Wayfire 0.10 and Qt 6.10.2, most with 6.12.1 too.
 */
#include "platform/dock/LayerStage.h"

#include "core/Geometry.h"
#include "platform/dock/Stages.h"
#include "platform/dock/WaylandOffers.h"

#include <QCoreApplication>
#include <QEvent>
#include <QGuiApplication>
#include <QHash>
#include <QLibrary>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <QWindow>

#include <algorithm>
#include <optional>
#include <utility>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

using layer::Keys;

constexpr int LostMs = 500;                                 ///< Until a screen that goes has gone for Qt, too.

class LayerStage final : public DockStage
{
public:
    LayerStage(ScreenWatch& screens, std::unique_ptr<layer::Shell> shell)
        : DockStage(screens), m_shell(std::move(shell)), m_keysAtOnce(m_shell->givesKeysAtOnce())
    {
        m_shell->dismissed = [this](const QWindow* window) { dismissed(window); };
        m_shell->pressed = [this](const QWindow* window) { questionsFirst(window); };
        // Before Qt moves them to another screen, which this kind of window cannot do while it is shown.
        connect(&screens, &ScreenWatch::leaving, this, [this](const QScreen* gone)
        {
            m_rooms.remove(gone);
            m_asked.remove(gone);
            for (QWidget* window : m_shown.keys()) { if (m_shown[window].screen == gone) { away(*window); } }
        });
    }
    ~LayerStage() override
    {
        // The windows live on without the module, a dialog without its answer would block the program unseen.
        for (const Dialog& dialog : QList(m_dialogs)) { if (dialog.window) { dialog.window->hide(); } }
        for (QWidget* window : m_shown.keys()) { away(*window); }
        m_shell.reset();
    }

    QRect freeArea(const QScreen& screen) const override
    {
        // Where the free part begins is not known, only its size. With panels at the bottom or on the right this is exact, with
        // others Qt is wrong by the panel about the mouse and right about everything inside the windows.
        const QRect all = screen.geometry();
        const QSize room = m_rooms.value(&screen);
        return { all.topLeft(), room.isEmpty() || !leavesRoom(screen) ? all.size() : room.boundedTo(all.size()) };
    }
    // The desktop answers each new size late, and the corner would tremble.
    bool canPullLive() const override { return false; }

protected:
    void apply() override
    {
        const QList<Piece> wanted = pieces();
        watchFilm();
        for (QWidget* window : m_shown.keys())
        {
            if (!screen() || std::ranges::find(wanted, window, &Piece::window) == wanted.end()) { away(*window); }
        }
        if (!screen()) { return; }
        for (const Piece& piece : wanted)
        {
            // First of all: a page higher than the free area would be put up twice.
            if (QScreen& target = screenOf(piece); !m_rooms.contains(&target)) { measureRoom(target); return; }
        }
        bool anew = false;
        for (const Piece& piece : wanted)
        {
            QWidget& window = *piece.window;
            Shown now = shownAs(piece);
            const Shown before = m_shown.value(&window);
            // What stands above a window that is put up anew has to follow it, or it would end up below.
            if (!window.isVisible() || before.screen != now.screen || before.scale != now.scale || before.place.corner != now.place.corner) { anew = true; }
            // Wayfire leaves the picture of the larger window behind when one gets smaller. KWin does not, and there it is seen.
            const bool shrinks = before.size.width() > now.size.width() || before.size.height() > now.size.height();
            if (shrinks && !m_keysAtOnce) { anew = true; }
            if (anew)
            {
                away(window);
                // Qt's side of the window keeps the scale of its last screen, also when it is shown on another one. It is made anew
                // then, and only then: before every showing it left an empty window that could be clicked.
                if (m_scales.value(&window, now.scale) != now.scale) { destroyHandle(window); }
                m_scales.insert(&window, now.scale);
                // Whatever says anything else when it is shown gets the keyboard, and opening must not take it.
                if (piece.takesKeys) { now.place.keys = m_keys = Keys::Never; }
                window.winId();
                m_shell->place(*window.windowHandle(), now.place);
                window.setGeometry(placeOf(piece));         // Qt measures menus and the mouse from there.
                m_shown.insert(&window, now);
                window.show();
                continue;
            }
            m_shown.insert(&window, now);
            if (before.place != now.place) { m_shell->place(*window.windowHandle(), now.place); }
            if (before.size != now.size) { m_shell->resize(*window.windowHandle(), now.size); }
            // Only when it has its new size: QWidget::move() would ask the desktop for the old one again.
            if (const QPoint at = placeOf(piece).topLeft(); window.size() == now.size && window.pos() != at) { window.move(at); }
        }
        for (const Dialog& each : QList(m_dialogs))         // A copy, because moving windows sends events.
        {
            Dialog* const dialog = each.window ? dialogOf(each.window) : nullptr;
            if (!dialog) { continue; }
            if (anew || dialog->lost) { raiseDialog(*dialog); }
            else { placeDialog(*dialog); }
        }
        // A panel may have come, gone or grown. Nobody tells, so it is asked whenever something is put up.
        if (anew) { measureRoom(*screen()); }
    }

    void giveKeys(QWidget& window, quint32) override
    {
        // KWin gives the keyboard to a window that starts to want it. The others wait for a click. There only one that wants it
        // for itself alone would get it sooner, and that one could not give it back: a click elsewhere would change nothing.
        if (!m_keysAtOnce) { return; }
        Dialog* const top = m_dialogs.isEmpty() ? nullptr : &m_dialogs.last();
        const QWidget* const wants = top ? top->window.get() : &window;
        if (!wants || qGuiApp->focusWindow() == wants->windowHandle()) { return; }
        for (const Keys keys : { Keys::Never, Keys::OnClick })
        {
            if (top) { setKeys(*top, keys); }
            else { setKeys(keys); }
        }
    }

    void openSheet(QWidget& window) override
    {
        QWidget* const over = window.parentWidget() ? window.parentWidget()->window() : nullptr;
        if (!m_shown.contains(keysWindow()) || !(m_shown.contains(over) || dialogOf(over))) { return; } // One of the full window.
        m_dialogs.removeIf([&](const Dialog& one) { return !one.window || one.window == &window; });
        m_dialogs.append({ .window = &window, .fromPage = window.pos() - keysWindow()->pos(), .keys = firstKeys() });
        window.windowHandle()->installEventFilter(this);
        m_unasked = false;                                  // When it closes, the desktop may choose the page by itself.
        placeDialog(m_dialogs.last());
    }

    void screensChanged() override
    {
        m_rooms.clear();
        m_asked.clear();
    }

    void forget(const QWidget* window) override
    {
        m_shown.removeIf([window](const auto& one) { return one.key() == window; });
        m_scales.remove(window);
    }

    bool eventFilter(QObject* watched, QEvent* event) override
    {
        auto* const window = qobject_cast<QWidget*>(watched);
        const QWidget* const keys = keysWindow();
        const bool page = keys && (watched == keys || watched == keys->windowHandle()); // Presses reach only the second one.
        Dialog* const dialog = dialogOf(watched);
        switch (event->type())
        {
        // Qt Widgets paint a window that is shown again before the desktop has agreed to it: a protocol error, and the end of
        // the program (Sway). The expose event that follows paints everything.
        case QEvent::UpdateRequest:
            if (window && window->windowHandle() && !window->windowHandle()->isExposed()) { return true; }
            break;
        case QEvent::Paint:
            // With this picture it is on the screen, and from now on a click may give it the keyboard. With KWin the wish itself
            // would, so there it waits for the first press, see giveKeys().
            if (page && m_keys == Keys::Never && !m_keysAtOnce)
            {
                QMetaObject::invokeMethod(this, [this]
                {
                    const QWidget* const now = keysWindow();
                    if (!now || !now->windowHandle()->isExposed()) { return; } // Put up anew meanwhile: its next picture will do.
                    m_unasked = !now->underMouse();
                    setKeys(Keys::OnClick);
                }, Qt::QueuedConnection);
            }
            if (window && dialog && dialog->keys == Keys::Never && !m_keysAtOnce)
            {
                QMetaObject::invokeMethod(window, [this, window]
                {
                    if (Dialog* const one = dialogOf(window); one && window->windowHandle()->isExposed()) { setKeys(*one, Keys::OnClick); }
                }, Qt::QueuedConnection);
            }
            break;
        case QEvent::MouseButtonPress:
        case QEvent::TouchBegin:
            if (dialog && watched == dialog->window->windowHandle()) { giveKeys(*dialog->window, 0); }
            [[fallthrough]];
        case QEvent::Enter:
            if (page) { m_unasked = false; }
            break;
        case QEvent::WindowActivate:
            // Later, because the touch that brought the keyboard may be the next event.
            if (page && m_unasked && !m_keysAtOnce) { QMetaObject::invokeMethod(this, &LayerStage::learn, Qt::QueuedConnection); }
            break;
        case QEvent::Resize:
        case QEvent::Move:
            // Its own doing. What comes from Qt's side of the window is a guess: a dialog on another screen than the first one
            // is said to be in the corner there (seen with Qt 6.10.2), and nothing but the program can move it.
            if (window && dialog && !event->spontaneous() && keys) { dialog->fromPage = window->pos() - keys->pos(); }
            // A dialog that grows would grow upwards from the dock's corner, and the page may move only now, see apply().
            if (window && (dialog || m_shown.contains(window))) { QMetaObject::invokeMethod(this, &LayerStage::refresh, Qt::QueuedConnection); }
            break;
        case QEvent::Hide:
            if (window && dialog && !event->spontaneous()) { dialogClosed(*window); }
            break;
        default: break;
        }
        return DockStage::eventFilter(watched, event);
    }

private:
    struct Shown
    {
        const QScreen* screen = nullptr;
        double scale = 0;
        layer::Place place;
        QSize size;
    };
    /** An open dialog above the page. */
    struct Dialog
    {
        QPointer<QWidget> window;
        QPoint fromPage;                                    ///< Where it stands, counted from the page's window.
        Keys keys = Keys::Never;
        bool lost = false;                                  ///< The desktop has taken it away.
    };

    QScreen& screenOf(const Piece& piece) const { return piece.spot.screen ? *piece.spot.screen : *screen(); }

    Shown shownAs(const Piece& piece) const
    {
        QScreen& target = screenOf(piece);
        const Qt::Edges corner = (geometry::onRight(piece.spot.corner) ? Qt::RightEdge : Qt::LeftEdge) | (geometry::onTop(piece.spot.corner) ? Qt::TopEdge : Qt::BottomEdge);
        return { &target, target.devicePixelRatio(), { .screen = &target, .corner = corner,
                 .inset = { piece.inset.x(), piece.inset.y(), piece.inset.x(), piece.inset.y() },
                 .keys = piece.takesKeys ? m_keys : Keys::Never, .layer = layerNow(), .besidePanels = leavesRoom(target) }, piece.size };
    }

    /** Any program can say that it is a panel, and that it needs all of the screen. */
    bool leavesRoom(const QScreen& screen) const
    {
        const QSize room = m_rooms.value(&screen);
        return room.isEmpty() || geometry::isLargePart(room, screen.geometry().size());
    }

    /** "Top" is above windows and below another program's film. */
    layer::Layer layerNow() const
    {
        return isBack() ? layer::Layer::Bottom : isCalled() && keysWindow() && m_film ? layer::Layer::Overlay : layer::Layer::Top;
    }

    /** Where the keyboard waits for a click, nobody hears that the user has left a dock that was called and never clicked. So a
     *  call ends with the film it was for, and at once without one. Where the desktop does not say, it lasts until the dock is
     *  folded. */
    void watchFilm()
    {
        QScreen* const where = isCalled() && keysWindow() ? screen() : nullptr;
        if (std::exchange(m_watched, where) == where) { return; }
        m_film = !m_shell->watchFilm(where, [this](bool film)
        {
            m_film = film;
            if (film) { refresh(); }
            else { endCall(); }
        });
    }

    void measureRoom(QScreen& target)
    {
        if (m_asked.contains(&target)) { return; }
        m_asked.insert(&target);
        m_shell->askRoom(target, [this, screen = &target](QSize room)
        {
            m_asked.remove(screen);
            if (m_rooms.contains(screen) && m_rooms.value(screen) == room) { return; }
            m_rooms.insert(screen, room);
            emit changed();
            refresh();                                      // For what has waited for the answer.
        });
    }

    void setKeys(Keys keys)
    {
        m_keys = keys;
        const auto page = m_shown.find(keysWindow());
        if (page == m_shown.end() || page->place.keys == keys) { return; }
        page->place.keys = keys;
        m_shell->place(*page.key()->windowHandle(), page->place);
    }

    /** The keyboard came with the wish and not with a click, so this desktop is one like KWin. Users say that of Hyprland
     *  and niri. The other program gets it back when the page is put up once more, and from now on the wish waits for the press. */
    void learn()
    {
        if (!std::exchange(m_unasked, false) || m_keysAtOnce) { return; }
        m_keysAtOnce = true;
        m_shown.clear();
        refresh();
    }

    Dialog* dialogOf(const QObject* watched)                ///< By the widget or by its window.
    {
        const auto found = std::ranges::find_if(m_dialogs, [watched](const Dialog& one) { return one.window && (one.window == watched || one.window->windowHandle() == watched); });
        return found == m_dialogs.end() ? nullptr : &*found;
    }

    void setKeys(Dialog& dialog, Keys keys)
    {
        if (std::exchange(dialog.keys, keys) != keys) { placeDialog(dialog); }
    }

    /** What a dialog says when it is shown. A page can open one at any time, and what the user types into another program at
     *  that moment must not go to it. So it gets the keyboard at once only if the program has it already; else it takes a click.
     *  Never for itself alone ("exclusive"), although only that gives it the keyboard on Sway without a click: that is the
     *  keyboard of the whole desktop, and a password for another program would end up in the question of a page. */
    static Keys firstKeys() { return qGuiApp->focusWindow() ? Keys::OnClick : Keys::Never; }

    /** Where a dialog goes: as it stands above the page, in the page's corner, layer and screen. */
    void placeDialog(Dialog& dialog)
    {
        const auto over = m_shown.constFind(keysWindow());
        if (over == m_shown.constEnd() || !dialog.window->windowHandle()) { return; }
        const QPoint wanted = over.key()->pos() + dialog.fromPage; // Where in the page is the theme's choice.
        const QRect area = freeArea(*over->screen);
        // Qt knows the whole screen only, so it may have put it under a panel.
        const QSize size = dialog.window->size();
        const QPoint last(area.x() + area.width() - size.width(), area.y() + area.height() - size.height());
        const QPoint at(std::max(area.x(), std::min(wanted.x(), last.x())), std::max(area.y(), std::min(wanted.y(), last.y())));
        const QMargins inset(at.x() - area.x(), at.y() - area.y(), last.x() - at.x(), last.y() - at.y());
        m_shell->place(*dialog.window->windowHandle(), { .screen = over->place.screen, .corner = over->place.corner, .inset = inset, .keys = dialog.keys,
                         .layer = over->place.layer, .besidePanels = over->place.besidePanels });
        if (dialog.window->pos() != wanted) { dialog.window->move(wanted); } // Qt measures menus from there.
    }

    /** The page was put up anew, perhaps on another screen, and is above its dialog now. */
    void raiseDialog(Dialog& dialog)
    {
        const auto over = m_shown.constFind(keysWindow());
        QWidget& window = *dialog.window;
        if (over == m_shown.constEnd() || !window.windowHandle()) { return; }
        dialog.lost = false;
        dialog.keys = firstKeys();
        placeDialog(dialog);
        m_shell->putUpAgain(*window.windowHandle());
    }

    void dialogClosed(QWidget& window)
    {
        m_dialogs.removeIf([&](const Dialog& one) { return one.window == &window; });
        QWindow* const handle = window.windowHandle();
        if (handle)
        {
            handle->removeEventFilter(this);
            m_shell->release(*handle);                      // The next time it may belong to an ordinary window.
        }
        // Not every desktop gives the keyboard back to the page. Only if the user was here at all.
        if (!handle || qGuiApp->focusWindow() != handle) { return; }
        QTimer::singleShot(0, this, [this] { if (QWidget* page = keysWindow()) { giveKeys(*page, 0); } });
    }

    /** KWin and Wayfire put a window that is clicked in front of the others, also the page while a question above it waits for
     *  an answer. Nobody would see then why nothing works any more. */
    void questionsFirst(const QWindow* pressed)
    {
        const auto isBehind = [this, pressed]
        {
            const QWidget* const page = keysWindow();
            return page && page->windowHandle() == pressed && m_shown.contains(const_cast<QWidget*>(page)) && !m_dialogs.isEmpty() && qGuiApp->modalWindow();
        };
        if (!isBehind()) { return; }
        // Later: this is in the middle of the event.
        QMetaObject::invokeMethod(this, [this, isBehind]
        {
            if (!isBehind()) { return; }
            for (const Dialog& each : QList(m_dialogs)) { if (Dialog* const one = each.window ? dialogOf(each.window) : nullptr) { raiseDialog(*one); } }
            if (QWidget* const page = keysWindow()) { giveKeys(*page, 0); } // The topmost question gets them.
        }, Qt::QueuedConnection);
    }

    void dismissed(const QWindow* window)
    {
        for (QWidget* one : m_shown.keys()) { if (one->windowHandle() == window) { away(*one); return; } }
        Dialog* const dialog = dialogOf(window);
        if (!dialog) { return; }
        // It comes back with the page when their screen has gone. If only the dialog went, the user has closed it, for example
        // with Alt+F4, and it must not go on blocking the page unseen.
        dialog->lost = true;
        QTimer::singleShot(LostMs, dialog->window, [this, stage = QPointer(this), gone = dialog->window.get()]
        {
            const Dialog* const one = stage ? dialogOf(gone) : nullptr;
            if (!one || !one->lost || !m_shown.contains(keysWindow()) || gone->close()) { return; }
            if (Dialog* stays = dialogOf(gone)) { raiseDialog(*stays); } // It wants an answer.
        });
    }

    /** Qt closes the dialogs of a window when it destroys its own side of it, and a closed dialog has given its answer. */
    static void destroyHandle(const QWidget& window)
    {
        QWindow* const handle = window.windowHandle();
        QList<QWindow*> above;
        for (QWindow* one : QGuiApplication::topLevelWindows()) { if (one->transientParent() == handle) { above.append(one); } }
        for (QWindow* one : std::as_const(above)) { one->setTransientParent(nullptr); }
        handle->destroy();
        for (QWindow* one : std::as_const(above)) { one->setTransientParent(handle); }
    }

    void away(QWidget& window)
    {
        m_shown.remove(&window);
        window.hide();
    }

    std::unique_ptr<layer::Shell> m_shell;
    bool m_keysAtOnce;                                      ///< Known of KWin, learned of others.
    bool m_unasked = false;                                 ///< The page's window may have the keyboard, and nobody was at it yet.
    Keys m_keys = Keys::Never;                              ///< Of the page's window.
    QHash<QWidget*, Shown> m_shown;
    QHash<const QWidget*, double> m_scales;                 ///< The one each window was last shown with.
    QList<Dialog> m_dialogs;                                ///< The topmost last.
    QHash<const QScreen*, QSize> m_rooms;                   ///< What panels leave free; empty where the desktop did not say.
    QSet<const QScreen*> m_asked;                           ///< About its room, without an answer yet.
    const QScreen* m_watched = nullptr;                     ///< Whether a film is there is told now. An address only.
    bool m_film = true;                                     ///< There may be one.
};

/** The full path, so that no search path and no variable has a say in what is loaded. */
QString moduleFile() { return QCoreApplication::applicationDirPath() + u"/" COMMSHUB_DOCK_MODULE_DIR "/libdocklayer.so"_s; }

QFunctionPointer fromModule(const QString& file, const char* function)
{
    // All of its symbols at once: one that this Qt lacks is an answer here and the end of the program later. It stays loaded,
    // because Qt keeps pointers to its tables.
    QLibrary module(file);
    module.setLoadHints(QLibrary::ResolveAllSymbolsHint | QLibrary::PreventUnloadHint);
    return module.resolve(function);
}

} // namespace

std::unique_ptr<layer::Shell> loadLayerShell(const QString& file, const char* qtVersion)
{
    const auto create = reinterpret_cast<layer::CreateShell>(fromModule(file, layer::CreateShellName));
    return std::unique_ptr<layer::Shell>(create ? create(qtVersion, COMMSHUB_LAYER_HEADER) : nullptr);
}

bool askStartToken(const QWindow* ours, std::function<void(const QString&)> answer)
{
    const auto ask = reinterpret_cast<layer::AskStartToken>(fromModule(moduleFile(), layer::AskStartTokenName));
    return ask && ask(qVersion(), COMMSHUB_LAYER_HEADER, ours, std::move(answer));
}

std::unique_ptr<DockStage> makeLayerStage(ScreenWatch& screens, std::unique_ptr<layer::Shell> shell)
{
    return std::make_unique<LayerStage>(screens, std::move(shell));
}

QString moduleIsMissing()
{
    const std::optional<QList<QByteArray>> offers = waylandOffers();
    if (offers && !offers->contains(LayerShellInterface)) { return desktopHasNoWay(); }
    return u"The dock's part for this desktop is missing or was made for another version of Qt."_s;
}

std::unique_ptr<DockStage> createLayerStage(ScreenWatch& screens, QString& problem)
{
    std::unique_ptr<layer::Shell> shell = loadLayerShell(moduleFile());
    if (shell && shell->available()) { return makeLayerStage(screens, std::move(shell)); }
    problem = shell ? desktopHasNoWay() : moduleIsMissing();
    return nullptr;
}

} // namespace hub
