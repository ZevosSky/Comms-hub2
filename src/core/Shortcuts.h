/**
 * @file Shortcuts.h
 * @brief Maps a key press to an app action. Port of electron/shortcuts.js. The same map serves the shell and pages.
 */
#pragma once

#include <Qt>

#include <optional>

namespace hub
{

struct Shortcut
{
    enum class Action { SelectIndex, Cycle, Reload, HardReload, ZoomIn, ZoomOut, ZoomReset, Find, Back, Forward, DevTools,
                        ToggleSettings, Swallow };
    Action action = Action::Swallow;
    int value = 0; ///< SelectIndex: 0-based index. Cycle: +1 or -1.
};

/** Nullopt: let the page have the key. Ctrl+W is Swallow: it must never close anything.
 *  AltGr arrives as Ctrl+Alt on Windows, so Ctrl shortcuts require Alt to be up. Held keys repeat only for zoom,
 *  cycle, back and forward. */
std::optional<Shortcut> resolveShortcut(int qtKey, Qt::KeyboardModifiers modifiers, bool autoRepeat);

} // namespace hub
