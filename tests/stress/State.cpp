/**
 * @file State.cpp
 * @brief See State.h. Only looks, and asks the widgets themselves: what the program believes is not what one sees.
 */
#include "State.h"

#include "Controls.h"
#include "pages/Pages.h"

#include "app/HubApp.h"
#include "boxes/Box.h"
#include "core/ConfigStore.h"
#include "core/ServiceManager.h"
#include "ui/ThemeHost.h"
#include "ui/Views.h"
#include "ui/Windows.h"
#include "ui/controls/Button.h"
#include "ui/controls/Text.h"
#include "ui/panel/PanelRows.h"
#include "ui/window/PageFrame.h"
#include "ui/window/ServiceList.h"

#include <QAbstractAnimation>
#include <QAbstractEventDispatcher>
#include <QApplication>
#include <QJsonArray>
#include <QScreen>
#include <QSet>
#include <QStyleHints>

#include <algorithm>

#if defined(__SANITIZE_ADDRESS__)
extern "C" size_t __sanitizer_get_current_allocated_bytes(); // Not every compiler brings the header along.
#elif defined(Q_OS_WIN)
#include <qt_windows.h>
#include <psapi.h>
#elif defined(__GLIBC__)
#include <malloc.h>
#endif

using namespace Qt::StringLiterals;
using namespace hub;

namespace stress
{

namespace
{

/** The dock's windows are not the program's children, so they are found by what they are. */
QList<QWidget*> ownWindows()
{
    QList<QWidget*> windows = windowsOnScreen();
    windows.removeIf([](const QWidget* window) { const QString kind = windowKind(window); return kind != "main"_L1 && kind != "strip"_L1 && kind != "bubble"_L1; });
    return windows;
}

} // namespace

qint64 heapBytes()
{
#if defined(__SANITIZE_ADDRESS__)
    return qint64(__sanitizer_get_current_allocated_bytes());
#elif defined(Q_OS_WIN)
    PROCESS_MEMORY_COUNTERS_EX counters {};
    counters.cb = sizeof(counters);
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters));
    return qint64(counters.PrivateUsage);
#elif defined(__GLIBC__)
    const struct mallinfo2 info = ::mallinfo2();
    return qint64(info.uordblks) + qint64(info.hblkhd);
#else
    return 0;
#endif
}

namespace
{

bool isInPanel(const QWidget& widget)
{
    for (const QWidget* one = &widget; one; one = one->parentWidget()) { if (qobject_cast<const PanelView*>(one)) { return true; } }
    return false;
}

} // namespace

Census census(const HubApp* hub)
{
    Census result;
    const QAbstractEventDispatcher* const loop = QAbstractEventDispatcher::instance();
    QSet<const QObject*> rowsWithSpare, rowsWithSpareText, areasWithSpare;
    const auto count = [&](const auto& self, const QObject* object) -> void
    {
        // The row of an app that could be opened before keeps that one button, unseen, while the app is hidden.
        if (const auto* button = qobject_cast<const ShellButton*>(object); button && button->isHidden() && qobject_cast<const PanelRow*>(button->parent()) && !rowsWithSpare.contains(button->parent()))
        {
            rowsWithSpare.insert(button->parent());
            return;
        }
        // And the row of one that could not be opened for a while keeps the text it had then, once.
        if (const auto* text = qobject_cast<const QLabel*>(object); text && text->isHidden() && !qobject_cast<const Label*>(text) && qobject_cast<const PanelRow*>(text->parent()) && !rowsWithSpareText.contains(text->parent()))
        {
            rowsWithSpareText.insert(text->parent());
            return;
        }
        // The words that faded away over a page stay as an empty widget until the next ones (PageArea::Parting).
        if (const auto* words = qobject_cast<const QWidget*>(object); words && words->isHidden() && words->testAttribute(Qt::WA_TransparentForMouseEvents) && qobject_cast<const PageArea*>(words->parent()) && !areasWithSpare.contains(words->parent()))
        {
            areasWithSpare.insert(words->parent());
            return;
        }
        // A heading of the panel: which there are depends on what the apps did before, for example "Asleep" or "Not opened yet".
        // One that is out of place would be seen by PaintChecks.
        if (const auto* label = qobject_cast<const Label*>(object); label && label->isVisible() && !qobject_cast<const PanelRow*>(label->parent()) && isInPanel(*label)) { return; }
        if (const auto* widget = qobject_cast<const QWidget*>(object))
        {
            ++result.widgets;
            ++result.kinds[QString::fromLatin1(widget->metaObject()->className())];
            const auto* const words = qobject_cast<const QLabel*>(widget);
            ++result.names[nameOf(widget) + (words ? u" \""_s + words->text().left(40) + u'"' : QString())];
        }
        if (const auto* animation = qobject_cast<const QAbstractAnimation*>(object); animation && animation->state() == QAbstractAnimation::Running) { ++result.moving; }
        for (const auto& timer : loop->timersForObject(const_cast<QObject*>(object)))
        {
            // The caret of a field that has the keyboard.
            if (object->parent() && object->parent()->inherits("QLineEdit") && QApplication::focusWidget() == object->parent() && std::chrono::duration_cast<std::chrono::milliseconds>(timer.interval).count() == QGuiApplication::styleHints()->cursorFlashTime() / 2) { continue; }
            ++result.timers;
            const QObject* const owner = object->parent() ? object->parent() : object;
            result.ticking.append(u"%1 %2 ms"_s.arg(QString::fromLatin1(owner->metaObject()->className())).arg(std::chrono::duration_cast<std::chrono::milliseconds>(timer.interval).count()));
        }
        for (const QObject* child : object->children()) { self(self, child); }
    };
    if (hub) { count(count, hub); }
    for (const QWidget* window : QApplication::topLevelWidgets())
    {
        if (window->parent()) { continue; }                 // Reached through that one.
        count(count, window);
    }
    result.windows = int(QApplication::topLevelWidgets().size());
    result.ticking.sort();
    result.heap = heapBytes();
    return result;
}

PageArea* pageArea(const HubApp& hub)
{
    if (const MainWindow* window = hub.mainWindow(); window && window->isVisible()) { return window->findChild<PageArea*>(); }
    for (const QWidget* window : ownWindows()) { if (windowKind(window) == "bubble"_L1) { return window->findChild<PageArea*>(); } }
    return nullptr;
}

State stateOf(const HubApp* hub, const Pages& pages)
{
    const auto placed = [](const QString& what, const QRect& rect) { return u"%1 %2,%3 %4x%5"_s.arg(what).arg(rect.x()).arg(rect.y()).arg(rect.width()).arg(rect.height()); };
    State state;
    state.census = census(hub);
    for (const QScreen* screen : QGuiApplication::screens()) { state.places.append(placed(u"screen"_s, screen->geometry())); }
    for (const QWidget* window : windowsOnScreen())
    {
        state.windows.append(windowKind(window));
        state.places.append(placed(windowKind(window), window->frameGeometry()));
        if (const auto* box = qobject_cast<const Box*>(window)) { state.boxes.append(box->text()); }
        if (qobject_cast<const MainWindow*>(window) || windowKind(window) == "strip"_L1)
        {
            for (const AppTile* tile : window->findChildren<AppTile*>())
            {
                if (!tile->isVisible() || !tile->tile().open) { continue; }
                const QString open = hub ? hub->config().config().settings.activeServiceId : QString();
                const bool isInFolder = std::ranges::any_of(tile->tile().apps, [&](const Service& app) { return app.id == open; });
                state.marked.append(isInFolder ? open : tile->id());
            }
        }
        if (windowKind(window) != "main"_L1 && windowKind(window) != "bubble"_L1) { continue; }
        const QWidget* bar = window->findChild<TitleBarView*>();
        if (!bar) { bar = window->findChild<BubbleBarView*>(); }
        if (!bar) { continue; }
        for (const Label* label : bar->findChildren<Label*>(Qt::FindDirectChildrenOnly)) { if (label->isVisible()) { state.title = label->text(); } }
    }
    const QWidget* focus = QApplication::focusWidget();
    state.focus = nameOf(focus);
    if (const QWidget* menu = QApplication::activePopupWidget()) { state.grab = windowKind(menu); }
    else if (const QWidget* mouse = QWidget::mouseGrabber()) { state.grab = nameOf(mouse); }
    else if (const QWidget* keyboard = QWidget::keyboardGrabber()) { state.grab = u"keys "_s + nameOf(keyboard); }
    const ThemeHost& look = ThemeHost::instance();
    state.theme = u"%1 %2 %3"_s.arg(look.themeId(), look.theme().setting().dark ? u"dark"_s : u"light"_s).arg(std::lround(look.theme().setting().textScale * 100));
    if (!hub) { return state; }

    const Settings& settings = hub->config().config().settings;
    state.open = settings.activeServiceId;
    state.loaded = hub->services().loadedIds();
    state.loaded.sort();
    if (const MainWindow* window = hub->mainWindow())
    {
        state.panel = window->isSidebarOpen();
        const FindBarView* bar = window->findChild<FindBarView*>();
        state.find = bar && bar->isVisible() && bar->isEnabled();
    }
    state.mode = settings.windowMode == WindowMode::Full ? u"full"_s : state.windows.contains("strip"_L1) ? u"dock"_s : u"dock folded"_s;
    if (const PageArea* area = pageArea(*hub))
    {
        const QWidget* page = area->page();
        if (area->showsState()) { state.page = u"-"_s; }
        else if (page && page->isVisible())
        {
            state.page = u"?"_s;
            for (const QString& id : std::as_const(state.loaded))
            {
                WebView* const view = hub->services().view(id);
                if (view && view->widget() == page) { state.page = id; break; }
            }
            // The page itself has the last word.
            WebView* const shown = state.page == "?"_L1 ? nullptr : hub->services().view(state.page);
            if (const QString says = shown ? pages.appOf(*shown) : QString(); !says.isEmpty()) { state.page = says; }
        }
    }
    return state;
}

QJsonObject toJson(const State& state)
{
    QJsonObject json;
    const auto text = [&](QLatin1StringView key, const QString& value) { if (!value.isEmpty()) { json.insert(key, value); } };
    const auto list = [&](QLatin1StringView key, const QStringList& value) { if (!value.isEmpty()) { json.insert(key, QJsonArray::fromStringList(value)); } };
    text("open"_L1, state.open);
    list("marked"_L1, state.marked);
    text("page"_L1, state.page);
    text("title"_L1, state.title);
    text("mode"_L1, state.mode);
    if (state.panel) { json.insert("panel"_L1, true); }
    if (state.find) { json.insert("find"_L1, true); }
    list("windows"_L1, state.windows);
    list("places"_L1, state.places);
    list("boxes"_L1, state.boxes);
    text("focus"_L1, state.focus);
    text("grab"_L1, state.grab);
    text("theme"_L1, state.theme);
    list("loaded"_L1, state.loaded);
    json.insert("widgets"_L1, state.census.widgets);
    json.insert("toplevels"_L1, state.census.windows);
    json.insert("moving"_L1, state.census.moving);
    json.insert("timers"_L1, state.census.timers);
    json.insert("heapKB"_L1, state.census.heap / 1024);
    return json;
}

} // namespace stress
