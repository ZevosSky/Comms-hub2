/**
 * @file Shortcuts.cpp
 * @brief The keyboard map. Qt reports the character a key types, so other layouts are matched by character.
 */
#include "core/Shortcuts.h"

namespace hub
{

namespace
{

using Action = Shortcut::Action;

/** 0..9 for a digit key, or -1. Num Lock digits arrive as the same keys. */
int digitOf(int qtKey, bool shift)
{
    if (qtKey >= Qt::Key_0 && qtKey <= Qt::Key_9) { return qtKey - Qt::Key_0; }
    if (shift) { return -1; }
    // French and Belgian digit keys type these without Shift. The others in that row (' - _) are ordinary keys elsewhere.
    switch (qtKey)
    {
    case Qt::Key_Ampersand: return 1;
    case Qt::Key_Eacute: return 2;
    case Qt::Key_QuoteDbl: return 3;
    case Qt::Key_ParenLeft: return 5;
    case Qt::Key_Egrave: return 7;
    case Qt::Key_Ccedilla: return 9;
    case Qt::Key_Agrave: return 0;
    default: return -1;
    }
}

/** The Latin key in the same place on a Russian or Ukrainian keyboard. Qt finds it itself when a Latin layout is also set up. */
int latinKeyFor(int qtKey)
{
    switch (qtKey)
    {
    case 0x041A: return Qt::Key_R;     // Ka
    case 0x0410: return Qt::Key_F;     // A
    case 0x0428: return Qt::Key_I;     // Sha
    case 0x0426: return Qt::Key_W;     // Tse
    case 0x0411: return Qt::Key_Comma; // Be
    default: return qtKey;
    }
}

std::optional<Shortcut> withControl(int typedKey, bool shift)
{
    const int qtKey = latinKeyFor(typedKey);
    switch (qtKey)
    {
    case Qt::Key_Tab: return Shortcut { Action::Cycle, shift ? -1 : 1 };
    case Qt::Key_Backtab: return Shortcut { Action::Cycle, -1 }; // Qt's name for Shift+Tab.
    case Qt::Key_Equal:
    case Qt::Key_Plus: return Shortcut { Action::ZoomIn };
    case Qt::Key_Minus:
    case Qt::Key_Underscore: return Shortcut { Action::ZoomOut };
    case Qt::Key_R: return Shortcut { shift ? Action::HardReload : Action::Reload };
    case Qt::Key_W: return Shortcut { Action::Swallow };
    default: break;
    }

    const int digit = digitOf(qtKey, shift);
    if (digit > 0) { return Shortcut { Action::SelectIndex, digit - 1 }; }
    if (shift) { return qtKey == Qt::Key_I ? std::optional(Shortcut { Action::DevTools }) : std::nullopt; }
    if (digit == 0) { return Shortcut { Action::ZoomReset }; }

    switch (qtKey)
    {
    case Qt::Key_PageDown: return Shortcut { Action::Cycle, 1 };
    case Qt::Key_PageUp: return Shortcut { Action::Cycle, -1 };
    case Qt::Key_F: return Shortcut { Action::Find };
    case Qt::Key_Comma: return Shortcut { Action::ToggleSettings };
    default: return std::nullopt;
    }
}

std::optional<Shortcut> resolvePress(int qtKey, Qt::KeyboardModifiers modifiers)
{
    // The keypad modifier says where the key is, not that something is held.
    const Qt::KeyboardModifiers held = modifiers & ~Qt::KeyboardModifiers(Qt::KeypadModifier);
    const bool shift = held.testFlag(Qt::ShiftModifier);
    const bool control = held.testFlag(Qt::ControlModifier);
    // Qt reports AltGr as Ctrl+Alt or as a group switch, depending on the platform. Either way it types a character.
    if (held.testAnyFlags(Qt::MetaModifier | Qt::GroupSwitchModifier)) { return std::nullopt; }
    if (held.testFlag(Qt::AltModifier))
    {
        if (held != Qt::AltModifier) { return std::nullopt; }
        if (qtKey == Qt::Key_Left) { return Shortcut { Action::Back }; }
        if (qtKey == Qt::Key_Right) { return Shortcut { Action::Forward }; }
        return std::nullopt;
    }
    if (qtKey == Qt::Key_F5) { return Shortcut { control || shift ? Action::HardReload : Action::Reload }; }
    if (control) { return withControl(qtKey, shift); }
    if (shift) { return std::nullopt; }

    switch (qtKey)
    {
    case Qt::Key_F12: return Shortcut { Action::DevTools };
    case Qt::Key_Back: return Shortcut { Action::Back }; // The browser keys some keyboards have.
    case Qt::Key_Forward: return Shortcut { Action::Forward };
    default: return std::nullopt;
    }
}

/** What may run again while the key is held. A held Ctrl+W stays swallowed, so its repeats never reach the engine. */
bool repeats(Action action)
{
    switch (action)
    {
    case Action::ZoomIn:
    case Action::ZoomOut:
    case Action::ZoomReset:
    case Action::Cycle:
    case Action::Back:
    case Action::Forward:
    case Action::Swallow: return true;
    default: return false;
    }
}

} // namespace

std::optional<Shortcut> resolveShortcut(int qtKey, Qt::KeyboardModifiers modifiers, bool autoRepeat)
{
    const std::optional<Shortcut> shortcut = resolvePress(qtKey, modifiers);
    if (shortcut && autoRepeat && !repeats(shortcut->action)) { return std::nullopt; }
    return shortcut;
}

} // namespace hub
