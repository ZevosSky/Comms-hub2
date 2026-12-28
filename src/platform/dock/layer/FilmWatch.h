/**
 * @file FilmWatch.h
 * @brief Whether another program's full-screen window is on a screen, through wlr-foreign-toplevel-management.
 *
 * The desktop tells about all open windows then, with their titles. So it is asked only for as long as somebody needs the
 * answer, and of all that it says only "full screen" and the screen are looked at.
 */
#pragma once

#include "Protocols.h"

#include <QObject>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace hub::layer
{

class FilmWatch final : public QObject
{
public:
    static constexpr uint32_t NeededVersion = 2;            ///< The one that says "full screen".

    /** `tell` is called later, never in the middle of an event: once with what is there, then for every change. */
    FilmWatch(QObject& parent, wl_display* display, wl_registry* registry, uint32_t name, const wl_output* where, std::function<void(bool)> tell);
    ~FilmWatch() override;

private:
    struct Window
    {
        FilmWatch& watch;
        zwlr_foreign_toplevel_handle_v1* handle;
        bool full = false;
        std::vector<const wl_output*> outputs {};           ///< None is known for a full-screen window on Sway: it may be on ours.
        bool mayHide() const;
    };

    void add(zwlr_foreign_toplevel_handle_v1* handle);
    void remove(const Window& window);
    void lookLater();

    const wl_output* m_where;
    std::function<void(bool)> m_tell;
    zwlr_foreign_toplevel_manager_v1* m_manager;
    wl_callback* m_all;                                     ///< Answered once the desktop has told about every window.
    std::vector<std::unique_ptr<Window>> m_windows;
    std::optional<bool> m_told;
    bool m_due = false;

    static const zwlr_foreign_toplevel_manager_v1_listener ManagerListener;
    static const zwlr_foreign_toplevel_handle_v1_listener WindowListener;
    static const wl_callback_listener AllListener;
};

} // namespace hub::layer
