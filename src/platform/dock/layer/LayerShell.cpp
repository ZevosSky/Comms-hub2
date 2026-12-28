/**
 * @file LayerShell.cpp
 * @brief The module libdocklayer.so: wlr-layer-shell for Qt's Wayland platform, on the classes that Qt has for shells of others
 *        (qwaylandclientshellapi_p.h: the same source fits several versions, the same binary only one).
 *
 * Qt owns a LayerSurface as long as its window is shown. ShellImpl keeps no more than a note of it.
 */
#include "FilmWatch.h"
#include "LayerShell.h"
#include "Protocols.h"

#include <QtWaylandClient/private/qwaylanddisplay_p.h>
#include <QtWaylandClient/private/qwaylandintegration_p.h>
#include <QtWaylandClient/private/qwaylandscreen_p.h>
#include <QtWaylandClient/private/qwaylandshellintegration_p.h>
#include <QtWaylandClient/private/qwaylandshellsurface_p.h>
#include <QtWaylandClient/private/qwaylandwindow_p.h>

#include <QGuiApplication>
#include <QHash>
#include <QPlatformSurfaceEvent>
#include <qpa/qwindowsysteminterface_p.h>

#include <algorithm>
#include <any>
#include <memory>
#include <optional>
#include <utility>

namespace hub::layer
{

namespace
{

using QtWaylandClient::QWaylandDisplay;
using QtWaylandClient::QWaylandScreen;
using QtWaylandClient::QWaylandShellSurface;
using QtWaylandClient::QWaylandWindow;

constexpr int KnownVersion = 4;                             // The one with keys on a click.
constexpr int KWinVersion = 3;                              // Plasma 5 has none, but takes "always" the same way (seen in the source of KWin 5.27).

QWaylandWindow* waylandWindow(QWindow& window) { return dynamic_cast<QWaylandWindow*>(window.handle()); }

wl_output* outputOf(const QScreen* screen)
{
    // Without any screen Qt has a stand-in, which is none of Wayland's.
    const auto* wayland = screen ? dynamic_cast<QWaylandScreen*>(screen->handle()) : nullptr;
    return wayland ? wayland->output() : nullptr;
}

uint32_t anchorsOf(Qt::Edges corner)
{
    uint32_t anchors = 0;
    if (corner.testFlag(Qt::TopEdge)) { anchors |= ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP; }
    if (corner.testFlag(Qt::BottomEdge)) { anchors |= ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM; }
    if (corner.testFlag(Qt::LeftEdge)) { anchors |= ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT; }
    if (corner.testFlag(Qt::RightEdge)) { anchors |= ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT; }
    return anchors;
}

class ShellImpl;

/** The role of one window while it is shown. */
class LayerSurface final : public QWaylandShellSurface
{
public:
    LayerSurface(ShellImpl& shell, zwlr_layer_shell_v1* object, QWaylandWindow* window, const Place& place);
    ~LayerSurface() override;

    /** Tells only what is new: Sway takes the keyboard away with every change, whatever it is. */
    void apply(const Place& place)
    {
        const bool first = !m_told;
        if (first || place.corner != m_told->corner) { zwlr_layer_surface_v1_set_anchor(m_surface, anchorsOf(place.corner)); }
        if (first || place.inset != m_told->inset)
        {
            zwlr_layer_surface_v1_set_margin(m_surface, place.inset.top(), place.inset.right(), place.inset.bottom(), place.inset.left());
        }
        if (first || place.keys != m_told->keys)
        {
            const bool onClick = zwlr_layer_surface_v1_get_version(m_surface) >= ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND_SINCE_VERSION;
            zwlr_layer_surface_v1_set_keyboard_interactivity(m_surface, uint32_t(place.keys == Keys::OnClick && !onClick ? Keys::Always : place.keys));
        }
        if (first || place.besidePanels != m_told->besidePanels)
        {
            zwlr_layer_surface_v1_set_exclusive_zone(m_surface, place.besidePanels ? 0 : -1); // Without room of its own.
        }
        if (!first && place.layer != m_told->layer) { zwlr_layer_surface_v1_set_layer(m_surface, uint32_t(place.layer)); }
        if (!first && place != *m_told) { window()->commit(); }
        m_told = place;
    }

    void ask(const QSize& size)
    {
        // The protocol ends the program for a size of nothing.
        const QSize wanted = size.expandedTo({ 1, 1 });
        if (std::exchange(m_asked, wanted) == wanted) { return; }
        zwlr_layer_surface_v1_set_size(m_surface, uint32_t(wanted.width()), uint32_t(wanted.height()));
    }

    // What Qt asks.
    bool isExposed() const override { return m_agreed; }
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    void setWindowSize(const QSize& size) override { ask(size); }
#else
    void setWindowGeometry(const QRect& place) override { ask(place.size()); }
#endif
    void applyConfigure() override
    {
        if (!m_given.isEmpty()) { resizeFromApplyConfigure(m_given); }
    }
    void attachPopup(QWaylandShellSurface* popup) override
    {
        // A menu has to belong to a window before it is shown, or the desktop ends the program.
        const std::any role = popup->surfaceRole();
        if (auto* const* object = std::any_cast<xdg_popup*>(&role)) { zwlr_layer_surface_v1_get_popup(m_surface, *object); }
    }

private:
    void agree(uint32_t serial, QSize size)
    {
        zwlr_layer_surface_v1_ack_configure(m_surface, serial);
        m_given = size;
        if (std::exchange(m_agreed, true)) { applyConfigureWhenPossible(); return; }
        applyConfigure();
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
        window()->updateExposure();
#else
        window()->sendRecursiveExposeEvent();
#endif
    }

    ShellImpl& m_shell;
    QWindow& m_shown;                                       ///< The window's own object is half gone when this one is destroyed.
    zwlr_layer_surface_v1* m_surface;
    std::optional<Place> m_told;
    QSize m_asked;
    QSize m_given;
    bool m_agreed = false;                                  ///< The desktop has answered: only now may the window have a picture.

    static const zwlr_layer_surface_v1_listener Listener;
};

/** Asks for all of a screen without ever showing anything: the answer is what panels leave free. */
class RoomQuestion final : public QObject
{
public:
    RoomQuestion(QObject& shell, zwlr_layer_shell_v1* object, QWaylandScreen& screen, std::function<void(QSize)> answer)
        : QObject(&shell), m_answer(std::move(answer)), m_plain(screen.display()->createSurface(nullptr))
        , m_surface(zwlr_layer_shell_v1_get_layer_surface(object, m_plain, screen.output(), ZWLR_LAYER_SHELL_V1_LAYER_TOP, "comms-hub-room"))
    {
        zwlr_layer_surface_v1_add_listener(m_surface, &Listener, this);
        zwlr_layer_surface_v1_set_anchor(m_surface, anchorsOf(Qt::TopEdge | Qt::BottomEdge | Qt::LeftEdge | Qt::RightEdge));
        wl_surface_commit(m_plain);
    }
    ~RoomQuestion() override
    {
        zwlr_layer_surface_v1_destroy(m_surface);
        wl_surface_destroy(m_plain);
    }

private:
    void done(QSize room)
    {
        deleteLater();                                      // Not at once: this is an event of its own surface.
        if (m_answer) { std::exchange(m_answer, {})(room); }
    }

    std::function<void(QSize)> m_answer;
    wl_surface* m_plain;
    zwlr_layer_surface_v1* m_surface;

    static const zwlr_layer_surface_v1_listener Listener;
};

const zwlr_layer_surface_v1_listener RoomQuestion::Listener = {
    .configure = [](void* data, zwlr_layer_surface_v1*, uint32_t, uint32_t width, uint32_t height)
    {
        static_cast<RoomQuestion*>(data)->done(QSize(int(width), int(height)));
    },
    .closed = [](void* data, zwlr_layer_surface_v1*) { static_cast<RoomQuestion*>(data)->done({}); },
};

/** Sees what comes from the desktop before Qt looks for somebody who may have it. */
class PressWatch final : public QWindowSystemEventHandler
{
public:
    explicit PressWatch(const Shell& shell) : m_shell(shell) { QWindowSystemInterfacePrivate::installWindowSystemEventHandler(this); }

    bool sendEvent(QWindowSystemInterfacePrivate::WindowSystemEvent* event) override
    {
        if (event->type == QWindowSystemInterfacePrivate::Mouse || event->type == QWindowSystemInterfacePrivate::Touch)
        {
            const auto* const user = static_cast<QWindowSystemInterfacePrivate::UserEvent*>(event);
            const bool isPress = event->type == QWindowSystemInterfacePrivate::Mouse
                ? static_cast<QWindowSystemInterfacePrivate::MouseEvent*>(event)->buttonType == QEvent::MouseButtonPress
                : static_cast<QWindowSystemInterfacePrivate::TouchEvent*>(event)->touchType == QEvent::TouchBegin;
            if (isPress && user->window && m_shell.pressed) { m_shell.pressed(user->window); }
        }
        return QWindowSystemEventHandler::sendEvent(event);
    }

private:
    const Shell& m_shell;
};

class ShellImpl final : public QWaylandClientExtension, public QtWaylandClient::QWaylandShellIntegration, public Shell
{
public:
    ShellImpl() : QWaylandClientExtension(KnownVersion)
    {
        QWaylandClientExtension::initialize();
    }
    ~ShellImpl() override
    {
        // Qt asks a window's shell whenever the window is shown, so none may keep this one.
        for (QWindow* window : m_places.keys()) { release(*window); }
        if (!m_object) { return; }
        if (zwlr_layer_shell_v1_get_version(m_object) >= ZWLR_LAYER_SHELL_V1_DESTROY_SINCE_VERSION) { zwlr_layer_shell_v1_destroy(m_object); }
        else { wl_proxy_destroy(reinterpret_cast<wl_proxy*>(m_object)); }
    }

    bool available() const override
    {
        // Elsewhere "always" would keep the keyboard of the whole desktop.
        return m_object && int(zwlr_layer_shell_v1_get_version(m_object)) >= (givesKeysAtOnce() ? KWinVersion : KnownVersion);
    }
    bool givesKeysAtOnce() const override
    {
        // Only KWin offers this one to every program (KWin 6.6.4, layershellv1window.cpp, handleAcceptsFocusChanged()).
        return integration()->display()->hasRegistryGlobal(u"org_kde_plasma_shell");
    }

    void place(QWindow& window, const Place& place) override
    {
        const bool known = m_places.contains(&window);
        m_places[&window] = place;
        if (!known)
        {
            window.installEventFilter(this);
            connect(&window, &QObject::destroyed, this, [this, gone = &window] { m_places.remove(gone); });
        }
        if (place.screen && window.screen() != place.screen) { window.setScreen(place.screen); }
        if (LayerSurface* const surface = m_shown.value(&window)) { surface->apply(place); }
        else { attach(window); }
    }

    void resize(QWindow& window, const QSize& size) override
    {
        LayerSurface* const surface = m_shown.value(&window);
        if (!surface) { window.resize(size); return; }
        surface->ask(size);
        surface->window()->commit();
    }

    void putUpAgain(QWindow& window) override
    {
        QWaylandWindow* const wayland = waylandWindow(window);
        if (!wayland || !window.isVisible()) { return; }
        wayland->setVisible(false);
        wayland->setVisible(true);
    }

    void release(QWindow& window) override
    {
        if (!m_places.remove(&window)) { return; }
        window.removeEventFilter(this);
        disconnect(&window, nullptr, this, nullptr);
        QWaylandWindow* const wayland = waylandWindow(window);
        if (!wayland) { return; }
        if (m_shown.contains(&window)) { wayland->setVisible(false); } // A role cannot change while it is in use.
        wayland->setShellIntegration(wayland->display()->shellIntegration());
    }

    void askRoom(QScreen& screen, std::function<void(QSize)> answer) override
    {
        auto* const wayland = dynamic_cast<QWaylandScreen*>(screen.handle());
        if (!wayland) { return; }
        auto* const question = new RoomQuestion(*this, m_object, *wayland, std::move(answer));
        connect(&screen, &QObject::destroyed, question, [question] { delete question; });
    }

    bool watchFilm(QScreen* screen, std::function<void(bool)> tell) override
    {
        m_films.reset();
        const auto* const wayland = screen ? dynamic_cast<QWaylandScreen*>(screen->handle()) : nullptr;
        if (!wayland) { return false; }
        const QList<QWaylandDisplay::RegistryGlobal> offers = wayland->display()->globals();
        const auto films = std::ranges::find(offers, QLatin1String(zwlr_foreign_toplevel_manager_v1_interface.name), &QWaylandDisplay::RegistryGlobal::interface);
        if (films == offers.end() || films->version < FilmWatch::NeededVersion) { return false; }
        m_films = std::make_unique<FilmWatch>(*this, wayland->display()->wl_display(), films->registry, films->id, outputOf(screen), std::move(tell));
        return true;
    }

    // Qt's side.
    bool initialize(QWaylandDisplay*) override { return available(); }
    QWaylandShellSurface* createShellSurface(QWaylandWindow* window) override
    {
        return new LayerSurface(*this, m_object, window, m_places.value(window->window()));
    }
    const wl_interface* extensionInterface() const override { return &zwlr_layer_shell_v1_interface; }
    void bind(wl_registry* registry, int id, int version) override
    {
        if (m_object) { return; }                           // A desktop that offers it twice.
        const int common = std::min({ version, KnownVersion, zwlr_layer_shell_v1_interface.version });
        setVersion(common);
        m_object = static_cast<zwlr_layer_shell_v1*>(wl_registry_bind(registry, uint32_t(id), &zwlr_layer_shell_v1_interface, uint32_t(common)));
    }

    QHash<QWindow*, LayerSurface*> m_shown;                 ///< Each one enters and leaves the list itself.

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        // Qt makes its own side of a window anew when the window's flags change, and it forgets the shell then.
        if (event->type() == QEvent::PlatformSurface && static_cast<QPlatformSurfaceEvent*>(event)->surfaceEventType() == QPlatformSurfaceEvent::SurfaceCreated)
        {
            attach(*static_cast<QWindow*>(watched));
        }
        return false;
    }

private:
    void attach(QWindow& window)
    {
        if (QWaylandWindow* const wayland = waylandWindow(window)) { wayland->setShellIntegration(this); }
    }

    zwlr_layer_shell_v1* m_object = nullptr;
    QHash<QWindow*, Place> m_places;                        ///< Of every window that place() was called for.
    std::unique_ptr<FilmWatch> m_films;                     ///< Only while somebody wants to know.
    const PressWatch m_presses{ *this };
};

LayerSurface::LayerSurface(ShellImpl& shell, zwlr_layer_shell_v1* object, QWaylandWindow* window, const Place& place)
    : QWaylandShellSurface(window), m_shell(shell), m_shown(*window->window())
    , m_surface(zwlr_layer_shell_v1_get_layer_surface(object, window->wlSurface(), outputOf(m_shown.screen()), uint32_t(place.layer), "comms-hub-dock"))
{
    m_shell.m_shown.insert(&m_shown, this);
    zwlr_layer_surface_v1_add_listener(m_surface, &Listener, this);
    apply(place);
    ask(window->geometry().size());
}

LayerSurface::~LayerSurface()
{
    m_shell.m_shown.remove(&m_shown);
    zwlr_layer_surface_v1_destroy(m_surface);
}

const zwlr_layer_surface_v1_listener LayerSurface::Listener = {
    .configure = [](void* data, zwlr_layer_surface_v1*, uint32_t serial, uint32_t width, uint32_t height)
    {
        static_cast<LayerSurface*>(data)->agree(serial, QSize(int(width), int(height)));
    },
    .closed = [](void* data, zwlr_layer_surface_v1*)
    {
        // Not at once: hiding the window destroys this object, and Qt is in the middle of its events.
        auto* const self = static_cast<LayerSurface*>(data);
        QMetaObject::invokeMethod(&self->m_shell, [shell = &self->m_shell, window = QPointer(&self->m_shown)]
        {
            if (window && shell->dismissed) { shell->dismissed(window); }
        }, Qt::QueuedConnection);
    },
};

} // namespace

} // namespace hub::layer

extern "C" Q_DECL_EXPORT hub::layer::Shell* commsHubLayerShell(const char* qtVersion, const char* thisHeader)
{
    if (qstrcmp(qtVersion, QT_VERSION_STR) != 0 || qstrcmp(thisHeader, COMMSHUB_LAYER_HEADER) != 0) { return nullptr; }
    if (!QGuiApplication::platformName().startsWith(QLatin1String("wayland"))) { return nullptr; }
    return new hub::layer::ShellImpl;
}
