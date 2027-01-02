/**
 * @file WayHome.cpp
 * @brief See WayHome.h.
 */
#include "WayHome.h"

#include "Controls.h"
#include "input/Input.h"

#include "app/HubApp.h"
#include "boxes/Box.h"
#include "core/ConfigStore.h"
#include "ui/Windows.h"

#include <QApplication>
#include <QPushButton>
#include <QScreen>

#include <algorithm>

using namespace Qt::StringLiterals;
using namespace hub;

namespace stress
{

namespace
{

constexpr int BoxHoldMs = 780;                              ///< Questions take no press before that. See boxes/InputHold.h.

Step keys(const QString& key, int pause = 0)
{
    Step step { .pause = pause, .action = u"keys"_s };
    step.keys = { key };
    return step;
}

/** Something only the desktop offers: its own close button, its task bar, the menu of the tray. */
Step byTheDesktop(const QString& event)
{
    Step step { .action = u"event"_s };
    step.event = event;
    return step;
}

/** The last window of a kind, or null. */
QWidget* windowOf(const QString& kind)
{
    QWidget* found = nullptr;
    for (QWidget* window : windowsOnScreen()) { if (windowKind(window) == kind) { found = window; } }
    return found;
}

} // namespace

std::optional<Step> pressOn(const QString& name, const Input& input)
{
    const std::optional<Control> control = findControl(name);
    if (!control || !control->enabled) { return std::nullopt; }
    // Something else lies there. On "offscreen" nobody knows what is above.
    const QWidget* const top = QApplication::topLevelAt(control->seen.center());
    if (QGuiApplication::platformName() != "offscreen"_L1 && top && top != control->widget->window()) { return std::nullopt; }
    // Too far out to be pressed: the window is fetched back first.
    const QPoint middle = control->seen.center();
    if (!QGuiApplication::screenAt(middle))
    {
        // There already, and larger than the screen: then it takes a key.
        const bool isThere = (control->widget->window()->pos() - QPoint(20, 20)).manhattanLength() < 60;
        return isThere ? std::nullopt : std::optional(byTheDesktop(u"to the middle"_s));
    }
    // The taskbar, or another window that is on top of everything: the press would go to that program, and ours would know nothing of it.
    if (input.strangerAt(middle)) { return std::nullopt; }
    Step step { .action = u"click"_s };
    step.first = { .control = name, .point = middle };
    step.hold = 20;
    return step;
}

std::optional<Step> nextStepHome(const HubApp& hub, const State& state, const Input& input)
{
    if (QApplication::activePopupWidget()) { return keys(u"Esc"_s); }
    if (state.windows.contains("file dialog"_L1)) { return keys(u"Esc"_s, 200); }
    // Of two boxes the newer one blocks the other: "Quit?" over what a page asks.
    const auto* box = qobject_cast<const Box*>(QApplication::activeModalWidget());
    if (!box) { box = qobject_cast<const Box*>(windowOf(u"box"_s)); }
    if (box && !box->buttons().isEmpty())
    {
        // The first button is the safe one. When it cannot be pressed, Escape means the same. A pop-out that asks whether it may
        // close shall do so.
        const bool isAboutPopOut = box->parentWidget() && qobject_cast<const PopupWindow*>(box->parentWidget()->window());
        std::optional<Step> step = pressOn(nameOf(isAboutPopOut ? box->buttons().constLast() : box->buttons().constFirst()), input);
        if (!step) { step = keys(u"Esc"_s); }
        step->pause = BoxHoldMs;
        return step;
    }
    if (state.windows.contains("box"_L1)) { return keys(u"Esc"_s, BoxHoldMs); }
    if (state.windows.contains("dialog"_L1))
    {
        for (const Control& control : controlsOnScreen(true)) { if (control.name.startsWith("dialog/"_L1) && control.name.endsWith("/Cancel"_L1)) { return pressOn(control.name, input).value_or(keys(u"Esc"_s)); } }
        return keys(u"Esc"_s);
    }
    // First the pop-out: it may have the keyboard, and then the page in full screen does not hear Escape.
    if (state.windows.contains("pop-out"_L1)) { return byTheDesktop(u"close pop-out"_s); }
    if (state.windows.contains("developer tools"_L1)) { return byTheDesktop(u"close developer tools"_s); }
    if (state.windows.contains("full screen"_L1)) { return keys(u"Esc"_s, 100); }

    const Settings& settings = hub.config().config().settings;
    if (settings.windowMode == WindowMode::Dock)
    {
        if (state.windows.contains("trigger"_L1)) { return pressOn(u"trigger"_s, input).value_or(byTheDesktop(u"tray open"_s)); }
        for (const Control& control : controlsOnScreen(true)) { if (control.name.endsWith("/Open full window"_L1)) { return pressOn(control.name, input).value_or(byTheDesktop(u"tray open"_s)); } }
        return byTheDesktop(u"reveal"_s);
    }
    if (!state.windows.contains("main"_L1)) { return byTheDesktop(u"reveal"_s); }
    if (state.find) { return pressOn(u"main/find/Close find bar"_s, input).value_or(keys(u"Esc"_s)); }

    const auto& services = hub.config().config().services;
    const auto first = std::ranges::find(services, true, &Service::enabled);
    if (first != services.end() && state.open != first->id) { return pressOn(u"main/rail/"_s + first->id, input).value_or(keys(u"Ctrl+1"_s)); }
    if (first != services.end() && state.page == "-"_L1)
    {
        // It could not be loaded, or was told to go.
        std::optional<Step> step = pressOn(u"main/title/Reload"_s, input);
        if (step) { step->pause = 300; }
        return step ? step : keys(u"Ctrl+R"_s, 300);
    }
    if (state.panel) { return pressOn(u"main/rail/Settings"_s, input).value_or(keys(u"Ctrl+,"_s)); }
    return std::nullopt;
}

} // namespace stress
