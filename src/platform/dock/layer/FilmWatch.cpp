/**
 * @file FilmWatch.cpp
 * @brief See FilmWatch.h.
 */
#include "FilmWatch.h"

#include <algorithm>
#include <span>
#include <utility>

namespace hub::layer
{

namespace
{

constexpr size_t MaxWindows = 1000;                         // Any program can open as many as it likes.

} // namespace

bool FilmWatch::Window::mayHide() const
{
    return full && (outputs.empty() || std::ranges::find(outputs, watch.m_where) != outputs.end());
}

FilmWatch::FilmWatch(QObject& parent, wl_display* display, wl_registry* registry, uint32_t name, const wl_output* where, std::function<void(bool)> tell)
    : QObject(&parent), m_where(where), m_tell(std::move(tell))
    , m_manager(static_cast<zwlr_foreign_toplevel_manager_v1*>(wl_registry_bind(registry, name, &zwlr_foreign_toplevel_manager_v1_interface, NeededVersion)))
    , m_all(wl_display_sync(display))
{
    zwlr_foreign_toplevel_manager_v1_add_listener(m_manager, &ManagerListener, this);
    wl_callback_add_listener(m_all, &AllListener, this);
}

FilmWatch::~FilmWatch()
{
    if (m_all) { wl_callback_destroy(m_all); }
    for (const std::unique_ptr<Window>& window : m_windows) { zwlr_foreign_toplevel_handle_v1_destroy(window->handle); }
    // What the desktop still says is dropped by the library.
    zwlr_foreign_toplevel_manager_v1_stop(m_manager);
    zwlr_foreign_toplevel_manager_v1_destroy(m_manager);
}

void FilmWatch::add(zwlr_foreign_toplevel_handle_v1* handle)
{
    if (m_windows.size() >= MaxWindows)
    {
        zwlr_foreign_toplevel_handle_v1_destroy(handle);
        return;
    }
    m_windows.push_back(std::make_unique<Window>(Window { .watch = *this, .handle = handle }));
    zwlr_foreign_toplevel_handle_v1_add_listener(handle, &WindowListener, m_windows.back().get());
}

void FilmWatch::remove(const Window& window)
{
    zwlr_foreign_toplevel_handle_v1_destroy(window.handle);
    std::erase_if(m_windows, [&window](const std::unique_ptr<Window>& one) { return one.get() == &window; });
    lookLater();
}

void FilmWatch::lookLater()
{
    if (m_all || std::exchange(m_due, true)) { return; }    // The first answer waits for all windows.
    QMetaObject::invokeMethod(this, [this]
    {
        m_due = false;
        const bool film = std::ranges::any_of(m_windows, [](const std::unique_ptr<Window>& one) { return one->mayHide(); });
        if (std::exchange(m_told, film) == film) { return; }
        const auto tell = m_tell;                           // It may be the end of this object.
        tell(film);
    }, Qt::QueuedConnection);
}

const wl_callback_listener FilmWatch::AllListener = {
    .done = [](void* data, wl_callback* callback, uint32_t)
    {
        auto* const self = static_cast<FilmWatch*>(data);
        wl_callback_destroy(callback);
        self->m_all = nullptr;
        self->lookLater();
    },
};

const zwlr_foreign_toplevel_manager_v1_listener FilmWatch::ManagerListener = {
    .toplevel = [](void* data, zwlr_foreign_toplevel_manager_v1*, zwlr_foreign_toplevel_handle_v1* handle) { static_cast<FilmWatch*>(data)->add(handle); },
    .finished = [](void*, zwlr_foreign_toplevel_manager_v1*) {},
};

const zwlr_foreign_toplevel_handle_v1_listener FilmWatch::WindowListener = {
    .title = [](void*, zwlr_foreign_toplevel_handle_v1*, const char*) {},
    .app_id = [](void*, zwlr_foreign_toplevel_handle_v1*, const char*) {},
    .output_enter = [](void* data, zwlr_foreign_toplevel_handle_v1*, wl_output* output)
    {
        std::vector<const wl_output*>& outputs = static_cast<Window*>(data)->outputs;
        if (std::ranges::find(outputs, output) == outputs.end()) { outputs.push_back(output); }
    },
    .output_leave = [](void* data, zwlr_foreign_toplevel_handle_v1*, wl_output* output)
    {
        std::erase(static_cast<Window*>(data)->outputs, output);
    },
    .state = [](void* data, zwlr_foreign_toplevel_handle_v1*, wl_array* states)
    {
        const std::span<const uint32_t> all(static_cast<const uint32_t*>(states->data), states->size / sizeof(uint32_t));
        const auto has = [all](uint32_t state) { return std::ranges::find(all, state) != all.end(); };
        static_cast<Window*>(data)->full = has(ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_FULLSCREEN) && !has(ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_MINIMIZED);
    },
    .done = [](void* data, zwlr_foreign_toplevel_handle_v1*) { static_cast<Window*>(data)->watch.lookLater(); },
    .closed = [](void* data, zwlr_foreign_toplevel_handle_v1*)
    {
        const auto* const window = static_cast<Window*>(data);
        window->watch.remove(*window);
    },
    .parent = [](void*, zwlr_foreign_toplevel_handle_v1*, zwlr_foreign_toplevel_handle_v1*) {},
};

} // namespace hub::layer
