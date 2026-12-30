/**
 * @file Desktop.cpp
 * @brief The Wayland desktop of the tests, on libwayland-server.
 */
#include "Desktop.h"

#include <wayland-server.h>

#define namespace scope                                     // The name of an argument, which C++ does not allow.
#include "wlr-layer-shell-unstable-v1-server.h"
#undef namespace
#include "wlr-foreign-toplevel-management-unstable-v1-server.h"
#include "xdg-activation-v1-server.h"
#include "xdg-shell-server.h"

#include "wlr-foreign-toplevel-management-unstable-v1-code.h"
#include "wlr-layer-shell-unstable-v1-code.h"
#include "xdg-activation-v1-code.h"
#include "xdg-shell-code.h"

#include <QHash>

#include <algorithm>
#include <future>
#include <memory>
#include <mutex>

#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>

// Newer libraries know more calls than the versions that are offered below.
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"

namespace
{

struct Output
{
    QByteArray name;
    QPoint at;
    int scale = 1;
    wl_global* global = nullptr;
};

/** A surface and its role, as far as the program has told. */
struct Known : Desktop::Surface
{
    Desktop::Books* books = nullptr;
    wl_resource* self = nullptr;
    wl_resource* part = nullptr;                            // zwlr_layer_surface_v1 or xdg_surface.
    wl_resource* inner = nullptr;                           // xdg_toplevel or xdg_popup.
    wl_resource* buffer = nullptr;
    bool attached = false;
    QSize told;                                             // The size of the last configure.
    uint32_t serial = 0;                                    // Of the last configure, until it is answered.
    bool agreed = false;
    bool hasParent = false;                                 // Of a popup.
    QList<wl_resource*> frames;
};

template<class T>
T* of(wl_resource* resource)
{
    return static_cast<T*>(wl_resource_get_user_data(resource));
}
void destroy(wl_client*, wl_resource* resource) { wl_resource_destroy(resource); }

} // namespace

struct Desktop::Books
{
    wl_display* display = nullptr;
    QList<std::shared_ptr<Output>> outputs;                 // Those that have gone stay, somebody may still ask.
    QList<Known*> known;
    QHash<wl_resource*, QSize> positioners;
    QList<wl_resource*> pointers;
    wl_global* layerShell = nullptr;
    wl_global* plasma = nullptr;
    wl_global* windows = nullptr;
    QList<wl_resource*> players;                            // One for each who has asked about windows: the one that may show a film.
    QByteArray film;                                        // The output with the film.
    wl_global* activation = nullptr;
    Desktop::Leave leave = Desktop::Leave::None;
    QHash<wl_resource*, Desktop::Question> asked;
    QList<Desktop::Question> questions;
    uint32_t pressed = 0;
    int age = 0;
    QList<std::function<void()>> todo;
    std::mutex lock;                                        // Of the list above.

    uint32_t serial() const { return wl_display_next_serial(display); }
    void commit(Known& surface);
};

namespace
{

void giveRole(Known& surface, Desktop::Role role, wl_resource* resource)
{
    surface.role = role;
    surface.part = resource;
    surface.age = ++surface.books->age;
}
void takeRole(Known* surface)
{
    if (!surface) { return; }
    if (surface->inner) { wl_resource_set_user_data(surface->inner, nullptr); } // It goes later when the program has died.
    const bool attached = surface->attached;
    static_cast<Desktop::Surface&>(*surface) = {};
    surface->part = surface->inner = nullptr;
    surface->attached = attached;
    surface->told = {};
    surface->serial = 0;
    surface->agreed = surface->hasParent = false;
}

// Popups and ordinary windows.

const struct xdg_popup_interface Popup = {
    .destroy = destroy,
    .grab = [](wl_client*, wl_resource*, wl_resource*, uint32_t) {},
    .reposition = [](wl_client*, wl_resource*, wl_resource*, uint32_t) {},
};
const struct xdg_toplevel_interface Toplevel = {
    .destroy = destroy,
    .set_parent = [](wl_client*, wl_resource*, wl_resource*) {},
    .set_title = [](wl_client*, wl_resource*, const char*) {},
    .set_app_id = [](wl_client*, wl_resource*, const char*) {},
    .show_window_menu = [](wl_client*, wl_resource*, wl_resource*, uint32_t, int32_t, int32_t) {},
    .move = [](wl_client*, wl_resource*, wl_resource*, uint32_t) {},
    .resize = [](wl_client*, wl_resource*, wl_resource*, uint32_t, uint32_t) {},
    .set_max_size = [](wl_client*, wl_resource*, int32_t, int32_t) {},
    .set_min_size = [](wl_client*, wl_resource*, int32_t, int32_t) {},
    .set_maximized = [](wl_client*, wl_resource*) {},
    .unset_maximized = [](wl_client*, wl_resource*) {},
    .set_fullscreen = [](wl_client*, wl_resource*, wl_resource*) {},
    .unset_fullscreen = [](wl_client*, wl_resource*) {},
    .set_minimized = [](wl_client*, wl_resource*) {},
};
void innerGone(wl_resource* resource)
{
    if (Known* const surface = of<Known>(resource)) { surface->inner = nullptr; surface->agreed = false; }
}
const struct xdg_surface_interface XdgSurface = {
    .destroy = destroy,
    .get_toplevel = [](wl_client* client, wl_resource* resource, uint32_t id)
    {
        Known* const surface = of<Known>(resource);
        surface->role = Desktop::Role::Window;
        surface->inner = wl_resource_create(client, &xdg_toplevel_interface, wl_resource_get_version(resource), id);
        wl_resource_set_implementation(surface->inner, &Toplevel, surface, innerGone);
    },
    .get_popup = [](wl_client* client, wl_resource* resource, uint32_t id, wl_resource* parent, wl_resource* positioner)
    {
        Known* const surface = of<Known>(resource);
        surface->role = Desktop::Role::Popup;
        surface->size = surface->books->positioners.value(positioner);
        surface->inner = wl_resource_create(client, &xdg_popup_interface, wl_resource_get_version(resource), id);
        wl_resource_set_implementation(surface->inner, &Popup, surface, innerGone);
        surface->hasParent = parent;
    },
    .set_window_geometry = [](wl_client*, wl_resource*, int32_t, int32_t, int32_t, int32_t) {},
    .ack_configure = [](wl_client*, wl_resource* resource, uint32_t serial)
    {
        // Not only that one: activate() sends others after it.
        if (Known* const surface = of<Known>(resource); surface && surface->serial != 0 && serial >= surface->serial) { surface->agreed = true; }
    },
};
const struct xdg_positioner_interface Positioner = {
    .destroy = destroy,
    .set_size = [](wl_client*, wl_resource* resource, int32_t width, int32_t height) { of<Desktop::Books>(resource)->positioners[resource] = { width, height }; },
    .set_anchor_rect = [](wl_client*, wl_resource*, int32_t, int32_t, int32_t, int32_t) {},
    .set_anchor = [](wl_client*, wl_resource*, uint32_t) {},
    .set_gravity = [](wl_client*, wl_resource*, uint32_t) {},
    .set_constraint_adjustment = [](wl_client*, wl_resource*, uint32_t) {},
    .set_offset = [](wl_client*, wl_resource*, int32_t, int32_t) {},
    .set_reactive = [](wl_client*, wl_resource*) {},
    .set_parent_size = [](wl_client*, wl_resource*, int32_t, int32_t) {},
    .set_parent_configure = [](wl_client*, wl_resource*, uint32_t) {},
};
const struct xdg_wm_base_interface WmBase = {
    .destroy = destroy,
    .create_positioner = [](wl_client* client, wl_resource* resource, uint32_t id)
    {
        wl_resource* const made = wl_resource_create(client, &xdg_positioner_interface, wl_resource_get_version(resource), id);
        wl_resource_set_implementation(made, &Positioner, of<void>(resource), [](wl_resource* gone) { of<Desktop::Books>(gone)->positioners.remove(gone); });
    },
    .get_xdg_surface = [](wl_client* client, wl_resource* resource, uint32_t id, wl_resource* plain)
    {
        Known* const surface = of<Known>(plain);
        if (surface->part) { wl_resource_post_error(resource, XDG_WM_BASE_ERROR_ROLE, "the surface has a role already"); return; }
        wl_resource* const made = wl_resource_create(client, &xdg_surface_interface, wl_resource_get_version(resource), id);
        wl_resource_set_implementation(made, &XdgSurface, surface, [](wl_resource* gone) { takeRole(of<Known>(gone)); });
        giveRole(*surface, Desktop::Role::None, made);
    },
    .pong = [](wl_client*, wl_resource*, uint32_t) {},
};

// Layer windows.

/** Every call that changes something goes through here: Sway takes the keyboard away with each of them. */
Known& changed(wl_resource* resource)
{
    ++of<Known>(resource)->changes;
    return *of<Known>(resource);
}
const struct zwlr_layer_surface_v1_interface LayerSurface = {
    .set_size = [](wl_client*, wl_resource* resource, uint32_t width, uint32_t height) { changed(resource).size = QSize(int(width), int(height)); },
    .set_anchor = [](wl_client*, wl_resource* resource, uint32_t anchors) { changed(resource).anchors = anchors; },
    .set_exclusive_zone = [](wl_client*, wl_resource* resource, int32_t zone) { changed(resource).zone = zone; },
    .set_margin = [](wl_client*, wl_resource* resource, int32_t top, int32_t right, int32_t bottom, int32_t left) { changed(resource).inset = { left, top, right, bottom }; },
    .set_keyboard_interactivity = [](wl_client*, wl_resource* resource, uint32_t keys)
    {
        if (keys == 2 && wl_resource_get_version(resource) < 4) { wl_resource_post_error(resource, ZWLR_LAYER_SURFACE_V1_ERROR_INVALID_KEYBOARD_INTERACTIVITY, "not in this version"); }
        changed(resource).keys = keys;
    },
    .get_popup = [](wl_client*, wl_resource*, wl_resource* popup) { of<Known>(popup)->overLayer = of<Known>(popup)->hasParent = true; },
    .ack_configure = [](wl_client*, wl_resource* resource, uint32_t serial)
    {
        if (Known* const surface = of<Known>(resource); surface->serial == serial) { surface->agreed = true; }
    },
    .destroy = destroy,
    .set_layer = [](wl_client*, wl_resource* resource, uint32_t layer) { changed(resource).layer = layer; },
    .set_exclusive_edge = [](wl_client*, wl_resource*, uint32_t) {},
};
const struct zwlr_layer_shell_v1_interface LayerShell = {
    .get_layer_surface = [](wl_client* client, wl_resource* resource, uint32_t id, wl_resource* plain, wl_resource* output, uint32_t layer, const char* name)
    {
        Known* const surface = of<Known>(plain);
        if (surface->part) { wl_resource_post_error(resource, ZWLR_LAYER_SHELL_V1_ERROR_ROLE, "the surface has a role already"); return; }
        wl_resource* const made = wl_resource_create(client, &zwlr_layer_surface_v1_interface, wl_resource_get_version(resource), id);
        wl_resource_set_implementation(made, &LayerSurface, surface, [](wl_resource* gone) { takeRole(of<Known>(gone)); });
        giveRole(*surface, Desktop::Role::Layer, made);
        surface->layer = layer;
        surface->name = name;
        surface->output = output ? of<Output>(output)->name : QByteArray("any");
    },
    .destroy = destroy,
};

// What every program needs.

const struct wl_surface_interface PlainSurface = {
    .destroy = destroy,
    .attach = [](wl_client*, wl_resource* resource, wl_resource* buffer, int32_t, int32_t)
    {
        Known* const surface = of<Known>(resource);
        surface->attached = buffer;
        surface->buffer = buffer;
        if (!buffer) { surface->picture = false; }
    },
    .damage = [](wl_client*, wl_resource*, int32_t, int32_t, int32_t, int32_t) {},
    .frame = [](wl_client* client, wl_resource* resource, uint32_t id) { of<Known>(resource)->frames.append(wl_resource_create(client, &wl_callback_interface, 1, id)); },
    .set_opaque_region = [](wl_client*, wl_resource*, wl_resource*) {},
    .set_input_region = [](wl_client*, wl_resource*, wl_resource*) {},
    .commit = [](wl_client*, wl_resource* resource) { of<Known>(resource)->books->commit(*of<Known>(resource)); },
    .set_buffer_transform = [](wl_client*, wl_resource*, int32_t) {},
    .set_buffer_scale = [](wl_client*, wl_resource*, int32_t) {},
    .damage_buffer = [](wl_client*, wl_resource*, int32_t, int32_t, int32_t, int32_t) {},
    .offset = [](wl_client*, wl_resource*, int32_t, int32_t) {},
};
const struct wl_region_interface Region = {
    .destroy = destroy,
    .add = [](wl_client*, wl_resource*, int32_t, int32_t, int32_t, int32_t) {},
    .subtract = [](wl_client*, wl_resource*, int32_t, int32_t, int32_t, int32_t) {},
};
const struct wl_compositor_interface Compositor = {
    .create_surface = [](wl_client* client, wl_resource* resource, uint32_t id)
    {
        auto* const surface = new Known;
        surface->books = of<Desktop::Books>(resource);
        surface->self = wl_resource_create(client, &wl_surface_interface, wl_resource_get_version(resource), id);
        surface->books->known.append(surface);
        wl_resource_set_implementation(surface->self, &PlainSurface, surface, [](wl_resource* gone)
        {
            Known* const old = of<Known>(gone);
            for (wl_resource* role : { old->part, old->inner }) { if (role) { wl_resource_set_user_data(role, nullptr); } }
            old->books->known.removeOne(old);
            delete old;
        });
    },
    .create_region = [](wl_client* client, wl_resource* resource, uint32_t id)
    {
        wl_resource_set_implementation(wl_resource_create(client, &wl_region_interface, wl_resource_get_version(resource), id), &Region, nullptr, nullptr);
    },
};
const struct wl_output_interface OutputCalls = { .release = destroy };
const struct wl_pointer_interface Pointer = {
    .set_cursor = [](wl_client*, wl_resource*, uint32_t, wl_resource*, int32_t, int32_t) {},
    .release = destroy,
};
const struct wl_seat_interface Seat = {
    .get_pointer = [](wl_client* client, wl_resource* resource, uint32_t id)
    {
        auto* const books = of<Desktop::Books>(resource);
        wl_resource* const made = wl_resource_create(client, &wl_pointer_interface, wl_resource_get_version(resource), id);
        wl_resource_set_implementation(made, &Pointer, books, [](wl_resource* gone) { of<Desktop::Books>(gone)->pointers.removeOne(gone); });
        books->pointers.append(made);
    },
    .get_keyboard = [](wl_client*, wl_resource*, uint32_t) {},
    .get_touch = [](wl_client*, wl_resource*, uint32_t) {},
    .release = destroy,
};

/** A bind function for an interface whose objects need no more than their functions and the books. */
template<const wl_interface* Interface, const auto* Calls>
void bindTo(wl_client* client, void* books, uint32_t version, uint32_t id)
{
    wl_resource_set_implementation(wl_resource_create(client, Interface, int(version), id), Calls, books, nullptr);
}
void bindOutput(wl_client* client, void* data, uint32_t version, uint32_t id)
{
    const auto* const output = static_cast<const Output*>(data);
    wl_resource* const made = wl_resource_create(client, &wl_output_interface, int(version), id);
    wl_resource_set_implementation(made, &OutputCalls, data, nullptr);
    wl_output_send_geometry(made, output->at.x(), output->at.y(), 0, 0, 0, "Test", "Screen", 0);
    const QSize pixels = Desktop::OutputSize * output->scale;
    wl_output_send_mode(made, WL_OUTPUT_MODE_CURRENT, pixels.width(), pixels.height(), 60000);
    wl_output_send_scale(made, output->scale);
    wl_output_send_name(made, output->name.constData());
    wl_output_send_done(made);
}

// The windows of other programs.

const struct zwlr_foreign_toplevel_handle_v1_interface Handle = {
    .set_maximized = [](wl_client*, wl_resource*) {},
    .unset_maximized = [](wl_client*, wl_resource*) {},
    .set_minimized = [](wl_client*, wl_resource*) {},
    .unset_minimized = [](wl_client*, wl_resource*) {},
    .activate = [](wl_client*, wl_resource*, wl_resource*) {},
    .close = [](wl_client*, wl_resource*) {},
    .set_rectangle = [](wl_client*, wl_resource*, wl_resource*, int32_t, int32_t, int32_t, int32_t) {},
    .destroy = destroy,
    .set_fullscreen = [](wl_client*, wl_resource*, wl_resource*) {},
    .unset_fullscreen = [](wl_client*, wl_resource*) {},
};
const struct zwlr_foreign_toplevel_manager_v1_interface Windows = {
    .stop = [](wl_client*, wl_resource* resource)
    {
        zwlr_foreign_toplevel_manager_v1_send_finished(resource);
        wl_resource_destroy(resource);
    },
};

/** Where the window is and what it does: a full-screen one on `film`, or an ordinary one on the first output. */
void describe(wl_resource* handle, const QByteArray& film)
{
    struct Told { wl_resource* handle; QByteArray output; } told { handle, film.isEmpty() ? QByteArray("left") : film };
    wl_client_for_each_resource(wl_resource_get_client(handle), [](wl_resource* one, void* data)
    {
        const auto* const to = static_cast<const Told*>(data);
        if (qstrcmp(wl_resource_get_class(one), wl_output_interface.name) != 0) { return WL_ITERATOR_CONTINUE; }
        if (of<Output>(one)->name == to->output) { zwlr_foreign_toplevel_handle_v1_send_output_enter(to->handle, one); }
        else { zwlr_foreign_toplevel_handle_v1_send_output_leave(to->handle, one); }
        return WL_ITERATOR_CONTINUE;
    }, &told);
    wl_array states;
    wl_array_init(&states);
    for (const uint32_t state : { ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_ACTIVATED, ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_FULLSCREEN })
    {
        if (state != ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_FULLSCREEN || !film.isEmpty()) { *static_cast<uint32_t*>(wl_array_add(&states, sizeof state)) = state; }
    }
    zwlr_foreign_toplevel_handle_v1_send_state(handle, &states);
    wl_array_release(&states);
    zwlr_foreign_toplevel_handle_v1_send_done(handle);
}
void bindWindows(wl_client* client, void* data, uint32_t version, uint32_t id)
{
    auto* const books = static_cast<Desktop::Books*>(data);
    wl_resource* const manager = wl_resource_create(client, &zwlr_foreign_toplevel_manager_v1_interface, int(version), id);
    wl_resource_set_implementation(manager, &Windows, books, nullptr);
    for (const bool player : { false, true })
    {
        wl_resource* const handle = wl_resource_create(client, &zwlr_foreign_toplevel_handle_v1_interface, int(version), 0);
        wl_resource_set_implementation(handle, &Handle, books, [](wl_resource* gone) { of<Desktop::Books>(gone)->players.removeAll(gone); });
        zwlr_foreign_toplevel_manager_v1_send_toplevel(manager, handle);
        zwlr_foreign_toplevel_handle_v1_send_title(handle, player ? "Player" : "Editor");
        zwlr_foreign_toplevel_handle_v1_send_app_id(handle, "test");
        if (player) { books->players.append(handle); }
        describe(handle, player ? books->film : QByteArray());
    }
}

// Who may come to the front.

const struct xdg_activation_token_v1_interface Token = {
    .set_serial = [](wl_client*, wl_resource* resource, uint32_t serial, wl_resource* seat)
    {
        Desktop::Question& question = of<Desktop::Books>(resource)->asked[resource];
        question.serial = serial;
        question.seat = seat != nullptr;
    },
    .set_app_id = [](wl_client*, wl_resource*, const char*) {},
    .set_surface = [](wl_client*, wl_resource* resource, wl_resource* surface)
    {
        Desktop::Question& question = of<Desktop::Books>(resource)->asked[resource];
        question.role = of<Known>(surface)->role;
        question.size = of<Known>(surface)->size;
    },
    .commit = [](wl_client*, wl_resource* resource)
    {
        auto* const books = of<Desktop::Books>(resource);
        books->questions.append(books->asked.value(resource));
        if (books->leave == Desktop::Leave::Given) { xdg_activation_token_v1_send_done(resource, "leave-" + QByteArray::number(books->questions.size())); }
        if (books->leave == Desktop::Leave::Refused) { xdg_activation_token_v1_send_done(resource, "not-granted-666"); }
    },
    .destroy = destroy,
};
const struct xdg_activation_v1_interface Activation = {
    .destroy = destroy,
    .get_activation_token = [](wl_client* client, wl_resource* resource, uint32_t id)
    {
        wl_resource* const made = wl_resource_create(client, &xdg_activation_token_v1_interface, wl_resource_get_version(resource), id);
        wl_resource_set_implementation(made, &Token, of<Desktop::Books>(resource), [](wl_resource* gone) { of<Desktop::Books>(gone)->asked.remove(gone); });
    },
    .activate = [](wl_client*, wl_resource*, const char*, wl_resource*) {},
};

void bindSeat(wl_client* client, void* books, uint32_t version, uint32_t id)
{
    wl_resource* const made = wl_resource_create(client, &wl_seat_interface, int(version), id);
    wl_resource_set_implementation(made, &Seat, books, nullptr);
    wl_seat_send_capabilities(made, WL_SEAT_CAPABILITY_POINTER);
    wl_seat_send_name(made, "seat");
}

const wl_interface PlasmaInterface = { "org_kde_plasma_shell", 1, 0, nullptr, 0, nullptr };

} // namespace

void Desktop::Books::commit(Known& surface)
{
    if (surface.part && surface.attached && !surface.agreed)
    {
        wl_resource_post_error(surface.part, 0, "a picture before the first configure was answered");
        return;
    }
    if (surface.role == Role::Popup && !surface.hasParent)
    {
        wl_resource_post_error(surface.part, 0, "a popup without a parent");
        return;
    }
    if (surface.role == Role::Layer && !surface.attached && surface.agreed && surface.picture) { surface.agreed = false; surface.told = {}; }
    surface.picture = surface.part && surface.attached;
    if (surface.role == Role::Layer)
    {
        constexpr uint32_t across = ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
        constexpr uint32_t along = ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM;
        QSize give = surface.size;
        if ((give.width() == 0 && (surface.anchors & across) != across) || (give.height() == 0 && (surface.anchors & along) != along))
        {
            wl_resource_post_error(surface.part, ZWLR_LAYER_SURFACE_V1_ERROR_INVALID_SIZE, "no size");
            return;
        }
        if (give.width() == 0) { give.setWidth(OutputSize.width()); }
        if (give.height() == 0) { give.setHeight(OutputSize.height() - PanelHeight); }
        if (std::exchange(surface.told, give) != give)
        {
            surface.serial = serial();
            zwlr_layer_surface_v1_send_configure(surface.part, surface.serial, uint32_t(give.width()), uint32_t(give.height()));
        }
    }
    else if (surface.inner && surface.serial == 0)
    {
        surface.serial = serial();
        if (surface.role == Role::Popup) { xdg_popup_send_configure(surface.inner, 0, 0, surface.size.width(), surface.size.height()); }
        else
        {
            wl_array none;
            wl_array_init(&none);
            xdg_toplevel_send_configure(surface.inner, 0, 0, &none);
        }
        xdg_surface_send_configure(surface.part, surface.serial);
    }
    if (surface.buffer) { wl_buffer_send_release(std::exchange(surface.buffer, nullptr)); }
    for (wl_resource* frame : std::exchange(surface.frames, {}))
    {
        wl_callback_send_done(frame, 0);
        wl_resource_destroy(frame);
    }
}

Desktop::Desktop()
    : m_display(wl_display_create()), m_wake(eventfd(0, EFD_CLOEXEC)), m_books(std::make_unique<Books>())
{
    Books* const books = m_books.get();
    books->display = m_display;
    int ends[2] {};
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends) != 0) { qFatal("no socket for the desktop"); }
    m_client = wl_client_create(m_display, ends[0]);
    qputenv("WAYLAND_SOCKET", QByteArray::number(ends[1])); // The library takes it, and removes it again.

    wl_display_init_shm(m_display);
    wl_global_create(m_display, &wl_compositor_interface, 5, books, bindTo<&wl_compositor_interface, &Compositor>);
    wl_global_create(m_display, &xdg_wm_base_interface, 3, books, bindTo<&xdg_wm_base_interface, &WmBase>);
    wl_global_create(m_display, &wl_seat_interface, 5, books, bindSeat);
    offerLayerShell(4);
    addOutput("left", {});
    m_ear = wl_event_loop_add_fd(wl_display_get_event_loop(m_display), m_wake, WL_EVENT_READABLE, [](int wake, uint32_t, void* data)
    {
        uint64_t times = 0;
        if (read(wake, &times, sizeof times) < 0) { return 0; }
        auto* const mine = static_cast<Books*>(data);
        QList<std::function<void()>> todo;
        {
            const std::lock_guard guard(mine->lock);
            todo.swap(mine->todo);
        }
        for (const std::function<void()>& what : std::as_const(todo)) { what(); }
        return 0;
    }, books);
    m_thread = std::thread([display = m_display] { wl_display_run(display); });
}

Desktop::~Desktop()
{
    onItsThread([this] { wl_display_terminate(m_display); });
    m_thread.join();
    wl_event_source_remove(m_ear);
    wl_display_destroy_clients(m_display);
    wl_display_destroy(m_display);
    close(m_wake);
}

void Desktop::onItsThread(const std::function<void()>& what)
{
    if (!m_thread.joinable()) { what(); return; }           // It is not running yet.
    std::promise<void> done;
    {
        const std::lock_guard guard(m_books->lock);
        m_books->todo.append([&] { what(); done.set_value(); });
    }
    const uint64_t once = 1;
    if (write(m_wake, &once, sizeof once) < 0) { qFatal("the desktop does not listen"); }
    done.get_future().wait();
}

void Desktop::addOutput(const QByteArray& name, QPoint at, int scale)
{
    onItsThread([&]
    {
        const auto output = std::make_shared<Output>(Output { name, at, scale });
        output->global = wl_global_create(m_display, &wl_output_interface, 4, output.get(), bindOutput);
        m_books->outputs.append(output);
    });
}

void Desktop::removeOutput(const QByteArray& name)
{
    onItsThread([&]
    {
        for (const Known* surface : std::as_const(m_books->known))
        {
            if (surface->role == Role::Layer && surface->output == name) { zwlr_layer_surface_v1_send_closed(surface->part); }
        }
        for (const std::shared_ptr<Output>& output : std::as_const(m_books->outputs))
        {
            if (output->name == name && output->global) { wl_global_remove(std::exchange(output->global, nullptr)); }
        }
    });
}

void Desktop::offerLayerShell(int version)
{
    onItsThread([&]
    {
        if (m_books->layerShell) { wl_global_remove(std::exchange(m_books->layerShell, nullptr)); }
        if (version > 0) { m_books->layerShell = wl_global_create(m_display, &zwlr_layer_shell_v1_interface, version, m_books.get(), bindTo<&zwlr_layer_shell_v1_interface, &LayerShell>); }
    });
}

void Desktop::offerPlasma(bool yes)
{
    onItsThread([&]
    {
        if (m_books->plasma) { wl_global_remove(std::exchange(m_books->plasma, nullptr)); }
        if (yes) { m_books->plasma = wl_global_create(m_display, &PlasmaInterface, 1, nullptr, [](wl_client*, void*, uint32_t, uint32_t) {}); }
    });
}

void Desktop::offerWindows(bool yes)
{
    onItsThread([&]
    {
        if (m_books->windows) { wl_global_remove(std::exchange(m_books->windows, nullptr)); }
        if (yes) { m_books->windows = wl_global_create(m_display, &zwlr_foreign_toplevel_manager_v1_interface, 3, m_books.get(), bindWindows); }
    });
}

void Desktop::offerLeave(Leave leave)
{
    onItsThread([&]
    {
        if (m_books->activation) { wl_global_remove(std::exchange(m_books->activation, nullptr)); }
        m_books->leave = leave;
        m_books->questions.clear();
        if (leave != Leave::None) { m_books->activation = wl_global_create(m_display, &xdg_activation_v1_interface, 1, m_books.get(), bindTo<&xdg_activation_v1_interface, &Activation>); }
    });
}

QList<Desktop::Question> Desktop::questions()
{
    QList<Question> all;
    onItsThread([&] { all = m_books->questions; });
    return all;
}

uint32_t Desktop::pressed()
{
    uint32_t serial = 0;
    onItsThread([&] { serial = m_books->pressed; });
    return serial;
}

void Desktop::film(const QByteArray& output)
{
    onItsThread([&]
    {
        m_books->film = output;
        for (wl_resource* player : std::as_const(m_books->players)) { describe(player, output); }
    });
}

void Desktop::closeTopmost()
{
    onItsThread([&]
    {
        const Known* top = nullptr;
        for (const Known* surface : std::as_const(m_books->known)) { if (surface->role == Role::Layer && (!top || surface->age > top->age)) { top = surface; } }
        if (top) { zwlr_layer_surface_v1_send_closed(top->part); }
    });
}

void Desktop::activate(bool yes)
{
    onItsThread([&]
    {
        const auto found = std::ranges::find(m_books->known, Role::Window, &Known::role);
        if (found == m_books->known.end() || !(*found)->inner) { return; }
        wl_array states;
        wl_array_init(&states);
        if (yes) { *static_cast<uint32_t*>(wl_array_add(&states, sizeof(uint32_t))) = XDG_TOPLEVEL_STATE_ACTIVATED; }
        xdg_toplevel_send_configure((*found)->inner, 0, 0, &states);
        wl_array_release(&states);
        xdg_surface_send_configure((*found)->part, m_books->serial());
    });
}

void Desktop::click(QPoint at, Role role, int which)
{
    onItsThread([&]
    {
        const auto found = std::ranges::find_if(m_books->known, [&](const Known* surface) { return surface->role == role && which-- == 0; });
        if (found == m_books->known.end()) { return; }
        for (wl_resource* pointer : std::as_const(m_books->pointers))
        {
            wl_pointer_send_enter(pointer, m_books->serial(), (*found)->self, wl_fixed_from_int(at.x()), wl_fixed_from_int(at.y()));
            wl_pointer_send_frame(pointer);
            for (const wl_pointer_button_state state : { WL_POINTER_BUTTON_STATE_PRESSED, WL_POINTER_BUTTON_STATE_RELEASED })
            {
                const uint32_t serial = m_books->serial();
                if (state == WL_POINTER_BUTTON_STATE_PRESSED) { m_books->pressed = serial; }
                wl_pointer_send_button(pointer, serial, 0, 0x110, state); // The left one.
                wl_pointer_send_frame(pointer);
            }
            wl_pointer_send_leave(pointer, m_books->serial(), (*found)->self);
            wl_pointer_send_frame(pointer);
        }
    });
}

QList<Desktop::Surface> Desktop::surfaces()
{
    QList<Surface> all;
    onItsThread([&]
    {
        for (const Known* surface : std::as_const(m_books->known)) { if (surface->role != Role::None) { all.append(*surface); } }
    });
    std::ranges::sort(all, {}, &Surface::age);
    return all;
}

QList<Desktop::Surface> Desktop::on(Role role)
{
    QList<Surface> all = surfaces();
    all.removeIf([role](const Surface& one) { return one.role != role; });
    return all;
}

QMap<QByteArray, int> Desktop::objects()
{
    QMap<QByteArray, int> all;
    onItsThread([&]
    {
        wl_client_for_each_resource(m_client, [](wl_resource* resource, void* data)
        {
            ++(*static_cast<QMap<QByteArray, int>*>(data))[wl_resource_get_class(resource)];
            return WL_ITERATOR_CONTINUE;
        }, &all);
    });
    return all;
}
