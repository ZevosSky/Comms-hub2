/**
 * @file Checks.cpp
 * @brief See Checks.h.
 *
 * Complaints: "marks", "page", "title", "mode", "theme", "panel-setting", "double-box", "double-window", "strange-window",
 * "window-hidden", "window-place", "grab-left", "button-stuck", "hover-left", "focus", "cut-text", "overlap", "covered", "settings-file",
 * "more-widgets", "more-windows", "more-timers", "more-animations".
 */
#include "Checks.h"

#include "ConfigDiff.h"
#include "Controls.h"
#include "input/Input.h"

#include "app/HubApp.h"
#include "core/ConfigStore.h"
#include "core/ServiceManager.h"
#include "engine/WebView.h"
#include "ui/Format.h"
#include "ui/ThemeHost.h"
#include "ui/Views.h"
#include "ui/Windows.h"
#include "ui/controls/Button.h"
#include "ui/controls/Text.h"
#include "ui/panel/PanelRows.h"
#include "ui/window/PageFrame.h"
#include "ui/window/ServiceList.h"

#include <QAbstractAnimation>
#include <QAbstractButton>
#include <QApplication>
#include <QCursor>
#include <QFile>
#include <QJsonDocument>
#include <QLineEdit>
#include <QScreen>
#include <QSet>
#include <QWindow>

#include <algorithm>
#include <cstdlib>
#include <optional>

using namespace Qt::StringLiterals;
using namespace hub;

namespace stress
{

namespace
{

constexpr int NarrowWidth = 1000;                           ///< See MainWindow.cpp.
constexpr int HandleHeight = 32;                            ///< The part of a window that one can take hold of.
constexpr int HandleWidth = 60;

/** Collects them, so that a check is one line. */
class Notes
{
public:
    void check(bool holds, const char* rule, const QString& text) { if (!holds) { m_list.append({ QString::fromLatin1(rule), text }); } }
    QList<Complaint> take() { return std::exchange(m_list, {}); }

private:
    QList<Complaint> m_list;
};

QString quoted(const QString& text) { return u'"' + text.left(80) + u'"'; }
QString placeOf(const QRect& rect) { return u"%1,%2 %3x%4"_s.arg(rect.x()).arg(rect.y()).arg(rect.width()).arg(rect.height()); }

bool isPage(const QWidget& widget)
{
    for (const QWidget* one = &widget; one; one = one->parentWidget())
    {
        if (const auto* area = qobject_cast<const PageArea*>(one->parentWidget()); area && area->page() == one) { return true; }
        if (const auto* popOut = qobject_cast<const PopupWindow*>(one)) { return popOut->view() && popOut->view()->widget() && popOut->view()->widget()->isAncestorOf(&widget); }
        if (one->isWindow()) { return windowKind(one) == "full screen"_L1; }
    }
    return false;
}

/** The part of a window whose controls stand side by side: a view, or the window itself. */
const QWidget* viewAround(const QWidget& widget)
{
    for (const QWidget* one = widget.parentWidget(); one; one = one->parentWidget())
    {
        const bool isView = qobject_cast<const PanelView*>(one) || qobject_cast<const RailView*>(one) || qobject_cast<const TitleBarView*>(one) || qobject_cast<const FindBarView*>(one)
                            || qobject_cast<const PageStateView*>(one) || qobject_cast<const BubbleBarView*>(one) || qobject_cast<const DockStripView*>(one);
        if (isView || one->isWindow()) { return one; }
    }
    return nullptr;
}

/**
 * On Windows a page has a window of its own, and then three have to agree: the widget, Qt's idea of that window, and Windows. Which of
 * them is wrong says who moved it and who was not told, so a complaint names them all.
 */
void checkPlaceOfPage(const PageArea& area, const Input& input, Notes& notes)
{
    const QWidget& page = *area.page();
    const QWidget& top = *area.window();
    const QWidget* const around = page.parentWidget();
    bool isThere = around == &area && page.geometry() == area.rect();
    QString more = around == &area ? QString() : u"; it is not there but in %1"_s.arg(around ? nameOf(around) : u"no window"_s);
    const QWindow* const own = page.testAttribute(Qt::WA_NativeWindow) && !top.isMinimized() ? page.windowHandle() : nullptr;
    if (const std::optional<InnerWindow> real = own ? input.inner(*own) : std::nullopt)
    {
        const double scale = page.devicePixelRatioF();
        const QRect wanted((QPointF(area.mapTo(&top, QPoint(0, 0))) * scale).toPoint(), (QSizeF(area.size()) * scale).toSize());
        const QPoint corner = real->place.topLeft() - wanted.topLeft();
        const QSize size = real->place.size() - wanted.size();
        const bool isInTop = top.windowHandle() && real->around == top.windowHandle()->winId();
        isThere = isThere && isInTop && corner.manhattanLength() <= 2 * scale && std::abs(size.width()) + std::abs(size.height()) <= 2 * scale;
        more += u"; its window should be at %1, Windows has it at %2 and Qt at %3, %4, in %5 %6, at a scale of %7"_s
                   .arg(placeOf(wanted), placeOf(real->place), placeOf(own->geometry()), real->isSeen ? u"seen"_s : u"hidden"_s,
                        isInTop ? u"the right window"_s : u"another window"_s, real->aroundTold, QString::number(scale));
    }
    notes.check(isThere, "page", u"The page is %1 and its place %2"_s.arg(placeOf(page.geometry()), placeOf(area.rect())) + more);
}

void checkWhatIsOpen(const HubApp& hub, const State& state, const Input& input, Notes& notes)
{
    const HubConfig& config = hub.config().config();
    const auto open = std::ranges::find(config.services, state.open, &Service::id);
    const bool isShown = open != config.services.end() && open->enabled;
    const bool full = config.settings.windowMode == WindowMode::Full;
    const bool hasRail = full ? state.windows.contains("main"_L1) : state.windows.contains("strip"_L1);
    if (hasRail)
    {
        const QStringList wanted = isShown ? QStringList(state.open) : QStringList();
        notes.check(state.marked == wanted, "marks", u"%1 is open and marked is: %2"_s.arg(quoted(state.open), state.marked.join(u", "_s)));
    }

    if (const PageArea* area = pageArea(hub); area && area->isVisible())
    {
        const ServiceState service = hub.services().state(state.open);
        WebView* const view = isShown ? hub.services().view(state.open) : nullptr;
        const QString wanted = view && !service.blank ? state.open : u"-"_s;
        notes.check(state.page == wanted, "page", u"%1 is open, the page should be %2 and is %3"_s.arg(quoted(state.open), quoted(wanted), quoted(state.page)));
        if (state.page == wanted && wanted != "-"_L1) { checkPlaceOfPage(*area, input, notes); }
        for (const QString& id : state.loaded)
        {
            WebView* const other = hub.services().view(id);
            // One that is disabled only waits until the open one has drawn.
            if (id == state.open || !other || !other->widget()) { continue; }
            const bool isSeen = other->widget()->isVisible() && other->widget()->isEnabled();
            notes.check(!isSeen, "page", u"The page of %1 is on the screen as well"_s.arg(quoted(id)));
        }
    }

    if (!state.title.isEmpty())
    {
        const QString wanted = isShown ? format::singleLine(open->name) : u"Comms Hub"_s;
        notes.check(state.title == wanted, "title", u"%1 is written where %2 is open"_s.arg(quoted(state.title), quoted(wanted)));
    }

    const ThemeHost& look = ThemeHost::instance();
    const bool known = std::ranges::find(look.themes(), config.settings.theme, &ThemeEntry::id) != look.themes().end();
    notes.check(!known || look.themeId() == config.settings.theme, "theme", u"The setting says %1, the windows %2"_s.arg(config.settings.theme, look.themeId()));
    if (config.settings.appearance != Appearance::System)
    {
        notes.check(look.theme().setting().dark == (config.settings.appearance == Appearance::Dark), "theme", u"The setting and the windows differ in light and dark"_s);
    }

    const MainWindow* main = hub.mainWindow();
    if (full && main && main->isVisible() && !main->isMinimized() && main->width() >= theme::current().measure(NarrowWidth))
    {
        notes.check(main->isSidebarOpen() == !config.settings.sidebarCollapsed, "panel-setting", u"The panel is %1, the setting says otherwise"_s.arg(main->isSidebarOpen() ? u"open"_s : u"closed"_s));
    }
}

void checkWindows(const HubApp& hub, const State& state, Notes& notes)
{
    const QStringList boxes = state.boxes;
    notes.check(QSet<QString>(boxes.cbegin(), boxes.cend()).size() == boxes.size(), "double-box", u"The same question twice: "_s + boxes.join(u" | "_s));
    for (const char* kind : { "main", "strip", "bubble", "trigger", "dialog", "menu", "file dialog" })
    {
        notes.check(state.windows.count(QString::fromLatin1(kind)) <= 1, "double-window", u"More than one window of the kind %1"_s.arg(QString::fromLatin1(kind)));
    }

    const bool away = state.windows.contains("full screen"_L1);
    const bool dock = state.windows.contains("strip"_L1) || state.windows.contains("bubble"_L1);
    const bool trigger = state.windows.contains("trigger"_L1);
    if (hub.config().config().settings.windowMode == WindowMode::Full) { notes.check(!dock && !trigger, "mode", u"The dock is on the screen in full mode"_s); }
    else
    {
        notes.check(!state.windows.contains("main"_L1), "mode", u"The main window is on the screen in dock mode"_s);
        notes.check(away || dock != trigger, "mode", dock ? u"The dock is open and folded at the same time"_s : u"Nothing of the dock is on the screen"_s);
        notes.check(state.windows.contains("strip"_L1) == state.windows.contains("bubble"_L1), "mode", u"Only one of the dock's two windows is on the screen"_s);
    }

    static const QSet<QString> known { u"main"_s, u"strip"_s, u"bubble"_s, u"trigger"_s, u"trigger below the strip"_s, u"edge"_s, u"dialog"_s, u"box"_s, u"menu"_s, u"pop-out"_s, u"file dialog"_s, u"full screen"_s, u"developer tools"_s };
    const QScreen* const primary = QGuiApplication::primaryScreen();
    for (const QWidget* window : windowsOnScreen())
    {
        const QString kind = windowKind(window);
        const QRect place = window->frameGeometry();
        notes.check(known.contains(kind), "strange-window", u"A window nobody asked for: %1 %2 at %3"_s.arg(kind, quoted(window->windowTitle()), placeOf(place)));
        if (!known.contains(kind) || kind == "full screen"_L1 || kind == "edge"_L1 || window->isFullScreen() || !primary) { continue; }
        if ((kind == "box"_L1 || kind == "dialog"_L1) && window->isActiveWindow() && QGuiApplication::platformName() != "offscreen"_L1)
        {
            const QWidget* const top = QApplication::topLevelAt(window->geometry().center());
            const bool isSeen = !top || top == window || top->isAncestorOf(window) || windowKind(top) == "box"_L1 || windowKind(top) == "dialog"_L1 || windowKind(top) == "menu"_L1;
            notes.check(isSeen, "window-hidden", u"%1 %2 waits for an answer below %3"_s.arg(kind, quoted(window->windowTitle()), windowKind(top)));
        }
        const QScreen* const screen = window->screen() ? window->screen() : primary;
        // Nobody can make these larger by hand. What does not fit has its buttons below the taskbar, where the driver does not press. The form
        // for an app is as high as the main window has room for, and that one may have been made larger than the screen.
        if ((kind == "box"_L1 || kind == "dialog"_L1) && isBesideTaskbar(hub).value_or(true))
        {
            const QSize free = screen->availableGeometry().size();
            notes.check(place.size().boundedTo(free) == place.size(), "window-place", u"%1 at %2 is larger than what is free, %3x%4"_s.arg(kind, placeOf(place)).arg(free.width()).arg(free.height()));
        }
        const bool isDock = kind == "strip"_L1 || kind == "bubble"_L1 || kind == "trigger"_L1;
        if (isDock || kind == "menu"_L1) { notes.check(screen->geometry().contains(place), "window-place", u"%1 at %2 sticks out of the screen"_s.arg(kind, placeOf(place))); }
        else
        {
            const QRect handle(place.x(), place.y(), place.width(), std::min(HandleHeight, place.height()));
            const bool reachable = std::ranges::any_of(QGuiApplication::screens(), [&](const QScreen* one)
            {
                const QRect part = one->availableGeometry() & handle;
                return part.width() >= std::min(HandleWidth, place.width()) && part.height() >= HandleHeight / 2;
            });
            notes.check(reachable, "window-place", u"The top of %1 at %2 cannot be reached"_s.arg(kind, placeOf(place)));
        }
    }
}

void checkInput(const State& state, Notes& notes)
{
    if (QApplication::mouseButtons() != Qt::NoButton) { return; }   // Then everything here may be so on purpose.
    const bool isMenu = QApplication::activePopupWidget() != nullptr;
    notes.check(state.grab.isEmpty() || isMenu, "grab-left", u"%1 holds the mouse or the keyboard"_s.arg(quoted(state.grab)));
    notes.check(!QApplication::overrideCursor(), "grab-left", u"The pointer still has a form for something that is over"_s);
    for (const QWidget* window : windowsOnScreen())
    {
        if (windowKind(window) == "file dialog"_L1) { continue; } // Qt's own.
        for (const auto* button : window->findChildren<QAbstractButton*>())
        {
            if (button->window() != window || !button->isVisible() || isPage(*button)) { continue; } // A window's children may be windows.
            notes.check(!button->isDown(), "button-stuck", nameOf(button) + u" looks pressed and nobody presses it"_s);
            const QRect seen(button->mapToGlobal(QPoint(0, 0)), button->size());
            // Behind a question that came meanwhile: Qt tells such a window about the pointer again when the question has gone.
            const QWidget* const modal = QApplication::activeModalWidget();
            if (modal && modal != window) { continue; }
            notes.check(!button->underMouse() || seen.contains(QCursor::pos()) || isMenu, "hover-left", nameOf(button) + u" looks as if the pointer were on it"_s);
        }
    }

    const QWidget* const window = QApplication::activeWindow();
    if (!window || isMenu) { return; }
    const QString kind = windowKind(window);
    if (kind == "strip"_L1 || kind == "trigger"_L1 || kind == "edge"_L1 || kind == "file dialog"_L1) { return; }
    const QWidget* const focus = QApplication::focusWidget();
    notes.check(focus, "focus", u"Nothing in the active window (%1) has the keyboard"_s.arg(kind));
    if (!focus) { return; }
    notes.check(focus->isVisible() && focus->isEnabled(), "focus", nameOf(focus) + u" has the keyboard and cannot be seen or used"_s);
    notes.check(focus->window() == window || isPage(*focus), "focus", u"%1 has the keyboard, the active window is %2"_s.arg(nameOf(focus), kind));
}

void checkTexts(const QWidget& window, Notes& notes)
{
    for (const auto* label : window.findChildren<QLabel*>())
    {
        if (!label->isVisible() || label->isWindow() || label->text().isEmpty() || label->visibleRegion().isEmpty() || isPage(*label)) { continue; }
        const QString text = quoted(label->text());
        const QRect parent = label->parentWidget()->rect();
        notes.check(label->x() >= parent.left() && label->geometry().right() <= parent.right() + 1, "cut-text", u"%1 in %2 sticks out at the side: %3 and its place is %4 wide"_s.arg(text, nameOf(label->parentWidget()), placeOf(label->geometry())).arg(parent.width()));
        const auto* own = qobject_cast<const Label*>(label);
        // The name of an app that cannot be opened is painted by its row, over as many lines as it needs. The label only tells it.
        if (!own && qobject_cast<const PanelRow*>(label->parentWidget())) { continue; }
        const bool wraps = own ? own->hasHeightForWidth() : label->wordWrap();
        if (wraps) { notes.check(label->height() >= label->heightForWidth(label->width()), "cut-text", u"%1 needs %2 pixels of height and has %3"_s.arg(text).arg(label->heightForWidth(label->width())).arg(label->height())); }
        else if (label->sizeHint().width() > label->width()) { notes.check(!label->toolTip().isEmpty(), "cut-text", u"%1 in %2 is cut and the whole text is nowhere"_s.arg(text, nameOf(label->parentWidget()))); }
    }
    for (const auto* button : window.findChildren<TextButton*>())
    {
        if (!button->isVisible() || button->visibleRegion().isEmpty()) { continue; }
        notes.check(button->width() >= button->sizeHint().width() && button->height() >= button->sizeHint().height(), "cut-text",
                    u"%1 needs %2x%3 and has %4"_s.arg(nameOf(button)).arg(button->sizeHint().width()).arg(button->sizeHint().height()).arg(placeOf(button->geometry())));
    }
    for (const auto* row : window.findChildren<PanelRow*>())
    {
        if (row->isVisible()) { notes.check(row->height() >= row->heightForWidth(row->width()), "cut-text", u"The row %1 needs %2 pixels of height and has %3"_s.arg(row->item().id).arg(row->heightForWidth(row->width())).arg(row->height())); }
    }
}

/** What lies on something else because it was made that way. */
bool belongsOn(const QWidget& upper, const QWidget& lower)
{
    // The command of an app row lies on the button that opens the app, which is as large as the row.
    const auto* row = qobject_cast<const PanelRow*>(upper.parentWidget());
    if (row && row->command() == &upper && lower.parentWidget() == row) { return true; }
    // The rows of the panel go on below the title bar and below its foot, out of sight. What covers them there takes the clicks.
    if (qobject_cast<const TitleBarView*>(&upper) && qobject_cast<const PanelRow*>(lower.parentWidget())) { return true; }
    if (upper.objectName() == "rowsBelowFoot"_L1) { return true; }
    if (const auto* foot = qobject_cast<const QAbstractButton*>(&upper); foot && foot->accessibleName() == "Go to the settings"_L1 && qobject_cast<const PanelRow*>(lower.parentWidget())) { return true; }
    // The arrows at the ends of the rail say that it goes on below them.
    const auto* arrow = qobject_cast<const QAbstractButton*>(&upper);
    return arrow && arrow->accessibleName().startsWith("More apps"_L1) && qobject_cast<const AppTile*>(&lower);
}

void checkPlaces(const QWidget& window, Notes& notes)
{
    struct Place
    {
        const QWidget* widget;
        const QWidget* view;
        QRect seen;
    };
    QList<Place> places;
    for (const auto* one : window.findChildren<QWidget*>())
    {
        const bool isControl = qobject_cast<const QAbstractButton*>(one) || qobject_cast<const QLineEdit*>(one);
        if (!isControl || !one->isVisible() || one->window() != &window || isPage(*one)) { continue; }
        const QRect seen = one->visibleRegion().boundingRect();
        if (seen.width() < 3 || seen.height() < 3) { continue; }
        places.append({ one, viewAround(*one), { one->mapTo(&window, seen.topLeft()), seen.size() } });
        // Of what is scrolled out for the most part, the rest may lie below the edge of the window that one pulls at.
        if (seen.height() * 2 < one->height()) { continue; }
        const QWidget* hit = window.childAt(places.constLast().seen.center());
        const bool isOn = hit && (hit == one || one->isAncestorOf(hit) || hit->isAncestorOf(one) || belongsOn(*hit, *one));
        notes.check(isOn, "covered", u"%1 lies over %2"_s.arg(hit ? nameOf(hit) : u"nothing"_s, nameOf(one)));
    }
    for (qsizetype i = 0; i < places.size(); ++i)
    {
        for (qsizetype j = i + 1; j < places.size(); ++j)
        {
            const Place& a = places.at(i);
            const Place& b = places.at(j);
            if (a.view != b.view || a.widget->isAncestorOf(b.widget) || b.widget->isAncestorOf(a.widget) || belongsOn(*a.widget, *b.widget) || belongsOn(*b.widget, *a.widget)) { continue; }
            const QRect both = a.seen & b.seen;
            notes.check(both.width() <= 1 || both.height() <= 1, "overlap", u"%1 and %2 share %3"_s.arg(nameOf(a.widget), nameOf(b.widget), placeOf(both)));
        }
    }
}

} // namespace

bool isAtRest(const HubApp& hub)
{
    for (const QString& id : hub.services().loadedIds()) { if (hub.services().state(id).status == ServiceStatus::Loading) { return false; } }
    for (const QWidget* window : QApplication::topLevelWidgets())
    {
        if (!window->isVisible()) { continue; }
        const QList<QAbstractAnimation*> animations = window->findChildren<QAbstractAnimation*>();
        if (std::ranges::any_of(animations, [](const QAbstractAnimation* one) { return one->state() == QAbstractAnimation::Running; })) { return false; }
    }
    return true;
}

QList<Complaint> lookAround(const HubApp& hub, const State& state, const Input& input)
{
    Notes notes;
    checkWhatIsOpen(hub, state, input, notes);
    checkWindows(hub, state, notes);
    checkInput(state, notes);
    for (const QWidget* window : windowsOnScreen())
    {
        const QString kind = windowKind(window);
        if (kind == "menu"_L1 || kind == "file dialog"_L1 || kind == "full screen"_L1) { continue; }
        checkTexts(*window, notes);
        checkPlaces(*window, notes);
    }
    return notes.take();
}

std::optional<bool> isBesideTaskbar(const HubApp& hub, int slack)
{
    const MainWindow* const window = hub.mainWindow();
    if (!window || !window->isVisible() || window->isMinimized() || window->isMaximized() || window->isFullScreen()) { return {}; }
    QRect place = window->geometry();
    place.setTop(window->frameGeometry().top());
    return window->screen()->availableGeometry().adjusted(-slack, 0, slack, slack).contains(place);
}

QList<Complaint> lookAtPlace(const HubApp& hub, const QString& when, int slack)
{
    if (isBesideTaskbar(hub, slack).value_or(true)) { return {}; }
    const QWidget& window = *hub.mainWindow();
    return { { u"window-place"_s, u"%1 the program has its window at %2, and only %3 are free"_s.arg(when, placeOf(window.frameGeometry()), placeOf(window.screen()->availableGeometry())) } };
}

QList<Complaint> lookAtSettingsFile(const HubConfig& believed, const QString& dataFolder)
{
    Notes notes;
    QFile file(dataFolder + u"/hub-config.json"_s);
    const bool opened = file.open(QIODevice::ReadOnly);
    notes.check(opened, "settings-file", u"There is none"_s);
    if (!opened) { return notes.take(); }
    QJsonParseError problem;
    const QJsonDocument saved = QJsonDocument::fromJson(file.readAll(), &problem);
    notes.check(saved.isObject(), "settings-file", u"It is not whole: "_s + problem.errorString());
    if (saved.isObject())
    {
        const QString different = differences(believed, configFromJson(saved.object()));
        notes.check(different.isEmpty(), "settings-file", u"In the file "_s + different);
    }
    return notes.take();
}

QList<Complaint> compare(const Census& before, const Census& now)
{
    Notes notes;
    QStringList kinds;
    for (auto kind = now.kinds.cbegin(); kind != now.kinds.cend(); ++kind)
    {
        if (const int more = kind.value() - before.kinds.value(kind.key()); more != 0) { kinds.append(u"%1 %2%3"_s.arg(kind.key(), more > 0 ? u"+"_s : QString()).arg(more)); }
    }
    kinds.sort();
    QStringList names;
    for (auto name = now.names.cbegin(); name != now.names.cend(); ++name) { if (name.value() > before.names.value(name.key())) { names.append(name.key()); } }
    names.sort();
    if (!names.isEmpty()) { kinds.append(u"new: "_s + names.first(std::min<qsizetype>(names.size(), 4)).join(u", "_s)); }
    QStringList ticking = now.ticking;
    for (const QString& timer : before.ticking) { ticking.removeOne(timer); }
    notes.check(now.widgets <= before.widgets, "more-widgets", u"%1 and not %2: %3"_s.arg(now.widgets).arg(before.widgets).arg(kinds.join(u", "_s)));
    notes.check(now.windows <= before.windows, "more-windows", u"%1 and not %2: %3"_s.arg(now.windows).arg(before.windows).arg(kinds.join(u", "_s)));
    notes.check(now.timers <= before.timers, "more-timers", u"%1 and not %2: %3"_s.arg(now.timers).arg(before.timers).arg(ticking.join(u", "_s)));
    notes.check(now.moving <= before.moving, "more-animations", u"%1 run and not %2"_s.arg(now.moving).arg(before.moving));
    return notes.take();
}

} // namespace stress
