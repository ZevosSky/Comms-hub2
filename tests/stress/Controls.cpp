/**
 * @file Controls.cpp
 * @brief See Controls.h. Knows the program's own classes, so that a name says what a user would.
 */
#include "Controls.h"

#include "boxes/Box.h"
#include "ui/Views.h"
#include "ui/Windows.h"
#include "ui/controls/Button.h"
#include "ui/dialogs/ServiceDialog.h"
#include "ui/panel/PanelRows.h"
#include "ui/window/PageFrame.h"
#include "ui/window/ServiceList.h"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QComboBox>
#include <QFileDialog>
#include <QHash>
#include <QLineEdit>
#include <QMenu>
#include <QRegion>
#include <QScreen>
#include <QScrollBar>
#include <QTextEdit>

#include <algorithm>
#include <tuple>

using namespace Qt::StringLiterals;
using namespace hub;

namespace stress
{

namespace
{

constexpr int LongestLabel = 48;

QString shortened(QString text)
{
    text = text.simplified();
    return text.size() > LongestLabel ? text.first(LongestLabel) + u"..."_s : text;
}

/** Two names of one button, by what it would do next. */
QString steady(const QString& label)
{
    static const QHash<QString, QString> same { { u"Close the settings"_s, u"Settings"_s }, { u"Restore"_s, u"Maximise"_s } };
    return same.value(label, label);
}

/** Which of the controls of a row this is, by the row's own words. The rest of them change with every figure. */
QString partOfRow(const PanelRow& row, const QWidget& widget)
{
    const panel::Item& item = row.item();
    const auto* button = qobject_cast<const QAbstractButton*>(&widget);
    if (!button) { return {}; }
    if (button == row.command()) { return item.command.text; }
    const QString label = button->accessibleName().isEmpty() ? button->text() : button->accessibleName();
    for (const panel::Command* one : { &item.less, &item.more, &item.command })
    {
        if (!one->text.isEmpty() && (label == one->text || label == one->accessibleName)) { return one->text; }
    }
    for (const panel::Option& option : item.options) { if (label == option.text) { return option.text; } }
    return item.kind == panel::Kind::Stepper ? u"value"_s : item.kind == panel::Kind::Choice ? u"list"_s : QString();
}

/** The word for a part of a window, or empty for a widget that only holds others. */
QString partName(const QWidget* widget)
{
    if (const auto* row = qobject_cast<const PanelRow*>(widget)) { return row->item().id; }
    if (const auto* tile = qobject_cast<const AppTile*>(widget)) { return tile->id(); }
    if (qobject_cast<const PanelView*>(widget)) { return u"panel"_s; }
    if (qobject_cast<const RailView*>(widget)) { return u"rail"_s; }
    if (qobject_cast<const TitleBarView*>(widget)) { return u"title"_s; }
    if (qobject_cast<const FindBarView*>(widget)) { return u"find"_s; }
    if (qobject_cast<const PageStateView*>(widget)) { return u"state"_s; }
    if (qobject_cast<const BubbleBarView*>(widget)) { return u"bar"_s; }
    if (qobject_cast<const AppPickerView*>(widget)) { return u"picker"_s; }
    if (qobject_cast<const AppFormView*>(widget)) { return u"form"_s; }
    if (qobject_cast<const PageArea*>(widget)) { return u"page"_s; }
    return {};
}

QString labelOf(const QWidget& widget)
{
    for (const QWidget* parent = &widget; parent && !parent->isWindow(); parent = parent->parentWidget())
    {
        if (const auto* row = qobject_cast<const PanelRow*>(parent)) { return partOfRow(*row, widget); }
    }
    QString label = widget.accessibleName();
    if (const auto* button = qobject_cast<const QAbstractButton*>(&widget); button && label.isEmpty()) { label = button->text(); }
    if (label.isEmpty() && !widget.objectName().startsWith("qt_"_L1)) { label = widget.objectName(); }
    return shortened(steady(label));
}

/** Whether this is a page or lies in one. What a page holds is not the program's. */
const QWidget* pageAround(const QWidget* widget)
{
    for (const QWidget* one = widget; one; one = one->parentWidget())
    {
        if (const auto* area = qobject_cast<const PageArea*>(one->parentWidget()); area && area->page() == one) { return one; }
        if (one->isWindow()) { return nullptr; }
    }
    return nullptr;
}

std::optional<ControlKind> kindOf(const QWidget& widget)
{
    if (qobject_cast<const QAbstractButton*>(&widget)) { return ControlKind::Button; }
    if (qobject_cast<const QLineEdit*>(&widget) || qobject_cast<const QTextEdit*>(&widget) || qobject_cast<const QAbstractSpinBox*>(&widget)) { return ControlKind::Field; }
    if (qobject_cast<const QScrollBar*>(&widget)) { return ControlKind::Scroll; }
    if (qobject_cast<const QAbstractItemView*>(&widget) || qobject_cast<const QComboBox*>(&widget)) { return ControlKind::Button; }
    if (const auto* area = qobject_cast<const PageArea*>(widget.parentWidget()); area && area->page() == &widget) { return ControlKind::Page; }
    return std::nullopt;
}

/** When the dock is opened by its handle, that stays below the strip for the time of a double click and shows nothing: all of it has one colour. */
bool isBelowStrip(const QWidget& handle)
{
    const auto isStrip = [&](const QWidget* one) { return one->isVisible() && one->windowTitle() == "Comms Hub Dock"_L1 && one->geometry().contains(handle.geometry()); };
    if (std::ranges::none_of(QApplication::topLevelWidgets(), isStrip)) { return false; }
    const QImage image = const_cast<QWidget&>(handle).grab().toImage();
    const QColor middle = image.pixelColor(image.rect().center());
    for (int y = image.height() / 4; y < image.height() * 3 / 4; ++y) { if (image.pixelColor(image.width() / 2, y) != middle) { return false; } }
    return true;
}

} // namespace

QString windowKind(const QWidget* window)
{
    if (!window) { return {}; }
    const QString title = window->windowTitle();
    if (qobject_cast<const MainWindow*>(window)) { return u"main"_s; }
    if (qobject_cast<const PopupWindow*>(window)) { return u"pop-out"_s; }
    if (qobject_cast<const ServiceDialog*>(window)) { return u"dialog"_s; }
    if (qobject_cast<const Sheet*>(window)) { return u"box"_s; }
    if (qobject_cast<const QMenu*>(window)) { return u"menu"_s; }
    if (qobject_cast<const QFileDialog*>(window)) { return u"file dialog"_s; }
    if (window->inherits("hub::DevToolsWindow")) { return u"developer tools"_s; } // Of one page engine only.
    if (title == "Comms Hub Dock Trigger"_L1) { return isBelowStrip(*window) ? u"trigger below the strip"_s : u"trigger"_s; }
    if (title == "Comms Hub Dock"_L1) { return u"strip"_s; }
    if (window->objectName() == "bubbleEdge"_L1) { return u"edge"_s; }
    if (window->windowType() == Qt::Tool && title == "Comms Hub"_L1) { return u"bubble"_s; }
    if (window->windowType() == Qt::ToolTip) { return u"tooltip"_s; }
    if (window->isFullScreen()) { return u"full screen"_s; }
    const QString own = window->objectName();
    return own.isEmpty() ? QString::fromLatin1(window->metaObject()->className()) : own;
}

QString nameOf(const QWidget* widget)
{
    if (!widget) { return {}; }
    QStringList parts;
    if (widget != widget->window())
    {
        const QString label = qobject_cast<const AppTile*>(widget) || qobject_cast<const PanelRow*>(widget) ? QString() : labelOf(*widget);
        if (!label.isEmpty()) { parts.prepend(label); }
        else if (partName(widget).isEmpty() && !pageAround(widget)) { parts.prepend(QString::fromLatin1(widget->metaObject()->className()).section(u':', -1)); }
    }
    for (const QWidget* one = widget; one && !one->isWindow(); one = one->parentWidget())
    {
        if (const QString part = partName(one); !part.isEmpty()) { parts.prepend(part); }
    }
    parts.prepend(windowKind(widget->window()));
    return parts.join(u'/');
}

QList<QWidget*> windowsOnScreen()
{
    QList<QWidget*> windows;
    for (QWidget* window : QApplication::topLevelWidgets())
    {
        const bool seen = window->isVisible() && !window->isMinimized() && !window->testAttribute(Qt::WA_DontShowOnScreen);
        if (seen && window->windowType() != Qt::ToolTip) { windows.append(window); }
    }
    // The order of Qt's list is that of a hash table. A seed has to find the same one each time.
    std::ranges::sort(windows, {}, [](const QWidget* window) { return std::tuple(windowKind(window), window->windowTitle(), window->x(), window->y()); });
    return windows;
}

QRect inReach(const QWidget& window, const QRect& part)
{
    static const QStringList below { u"main"_s, u"dialog"_s, u"box"_s, u"pop-out"_s, u"file dialog"_s, u"developer tools"_s };
    if (window.isFullScreen() || !below.contains(windowKind(&window))) { return part; }
    QRegion bars;
    for (const QScreen* screen : QGuiApplication::screens()) { bars += QRegion(screen->geometry()) - screen->availableGeometry(); }
    return bars.intersects(part) ? (QRegion(part) - bars).boundingRect() : part;
}

QList<Control> controlsOnScreen(bool all)
{
    QList<QWidget*> windows = windowsOnScreen();
    if (!all)
    {
        if (QWidget* menu = QApplication::activePopupWidget()) { windows = { menu }; }
        else if (QWidget* dialog = QApplication::activeModalWidget(); dialog && dialog->isVisible())
        {
            // Behind it nothing takes a press: neither the window that it belongs to nor, for one that belongs to all, any other.
            const auto isBehind = [&](const QWidget* window)
            {
                for (const QWidget* one = dialog->parentWidget(); one; one = one->parentWidget()) { if (one->window() == window) { return true; } }
                return window != dialog && dialog->windowModality() == Qt::ApplicationModal;
            };
            windows.removeIf(isBehind);
        }
    }
    QList<Control> controls;
    const auto add = [&](const QString& name, QWidget* widget, const QRect& seen, ControlKind kind, bool enabled)
    {
        const auto same = std::ranges::count_if(controls, [&](const Control& one) { return one.name == name || one.name.startsWith(name + u" #"_s); });
        controls.append({ same == 0 ? name : name + u" #%1"_s.arg(same + 1), widget, seen, kind, enabled });
    };
    for (QWidget* window : std::as_const(windows))
    {
        if (auto* menu = qobject_cast<QMenu*>(window))
        {
            for (QAction* action : menu->actions())
            {
                if (action->isSeparator() || !action->isVisible()) { continue; }
                const QRect place = menu->actionGeometry(action);
                add(u"menu/"_s + shortened(action->text()), menu, { menu->mapToGlobal(place.topLeft()), place.size() }, ControlKind::Menu, action->isEnabled());
            }
            continue;
        }
        if (window->testAttribute(Qt::WA_TransparentForMouseEvents) || (window->windowFlags() & Qt::WindowTransparentForInput)) { continue; }
        if (windowKind(window) == "trigger below the strip"_L1) { continue; }
        QList<QWidget*> parts = window->findChildren<QWidget*>();
        if (qobject_cast<QAbstractButton*>(window)) { parts.append(window); }
        for (QWidget* part : std::as_const(parts))
        {
            if (!part->isVisible() || part->window() != window) { continue; }
            const std::optional<ControlKind> kind = kindOf(*part);
            if (!kind) { continue; }
            const QRect visible = part->visibleRegion().boundingRect();
            const QRect seen = inReach(*window, { part->mapToGlobal(visible.topLeft()), visible.size() });
            if (seen.width() < 2 || seen.height() < 2) { continue; }
            add(nameOf(part), part, seen, *kind, takesPresses(*part));
        }
        const QString kind = windowKind(window);
        if (const QRect ground = inReach(*window, { window->mapToGlobal(QPoint(0, 0)), window->size() }); !ground.isEmpty()) { add(kind, window, ground, ControlKind::Ground, true); }
    }
    return controls;
}

std::optional<Control> findControl(const QString& name)
{
    const QList<Control> controls = controlsOnScreen(true);
    const auto found = std::ranges::find(controls, name, &Control::name);
    return found == controls.end() ? std::nullopt : std::optional(*found);
}

bool takesPresses(const QWidget& widget)
{
    const auto* const button = qobject_cast<const ShellButton*>(&widget);
    return button ? button->isUseful() : widget.isEnabled();
}

bool endsTheProgram(const QString& name)
{
    return name.endsWith("/Close"_L1) || name.contains("Quit"_L1) || name.contains("/Restart"_L1);
}

bool isOfPage(const QString& name)
{
    return name.contains("/page/"_L1) || name.startsWith("pop-out/"_L1) || name.startsWith("full screen/"_L1);
}

QStringList namesToPress(const QStringList& windowKinds)
{
    QStringList names;
    for (const QWidget* window : windowsOnScreen())
    {
        if (!windowKinds.contains(windowKind(window))) { continue; }
        for (const auto* button : window->findChildren<QAbstractButton*>())
        {
            const QString name = nameOf(button);
            if (button->isVisible() && takesPresses(*button) && !names.contains(name) && !isOfPage(name) && !endsTheProgram(name)) { names.append(name); }
        }
    }
    return names;
}

void scrollTo(const QString& name)
{
    for (const QWidget* window : windowsOnScreen())
    {
        auto* const panel = window->findChild<PanelView*>();
        if (!panel) { continue; }
        for (const auto* button : panel->findChildren<QAbstractButton*>())
        {
            if (!button->isVisible() || nameOf(button) != name) { continue; }
            const int below = button->mapTo(panel, button->rect().center()).y() - panel->height() / 2;
            if (button->visibleRegion().boundingRect().height() < button->height()) { panel->setScrollPosition(panel->scrollPosition() + below); }
            return;
        }
    }
}

QString nameAt(QPoint point)
{
    QWidget* const window = QApplication::topLevelAt(point);
    if (!window) { return {}; }
    if (const auto* menu = qobject_cast<QMenu*>(window))
    {
        const QAction* action = menu->actionAt(menu->mapFromGlobal(point));
        return action ? u"menu/"_s + shortened(action->text()) : u"menu"_s;
    }
    const QWidget* hit = window->childAt(window->mapFromGlobal(point));
    return nameOf(hit ? hit : window);
}

} // namespace stress
