/**
 * @file Accessible.cpp
 * @brief See Accessible.h.
 */
#include "ui/Accessible.h"

#include "ui/Windows.h"
#include "ui/controls/Button.h"
#include "ui/panel/PanelRows.h"

#include <QAccessible>
#include <QAccessibleObject>
#include <QAccessibleWidget>
#include <QAction>
#include <QApplication>
#include <QKeySequence>
#include <QMenu>
#include <QPointer>
#include <QRadioButton>
#include <QToolButton>

#include <algorithm>

namespace hub::accessible
{

namespace
{

class LayersInterface : public QAccessibleWidget
{
public:
    using QAccessibleWidget::QAccessibleWidget;
    QAccessibleInterface* childAt(int x, int y) const override
    {
        QWidget* const all = widget();
        QWidget* child = all->childAt(all->mapFromGlobal(QPoint(x, y)));
        while (child && child->parentWidget() != all) { child = child->parentWidget(); }
        return child ? QAccessible::queryAccessibleInterface(child) : nullptr;
    }
};

bool isWithin(const QWidget* inner, const QWidget* outer)
{
    while (inner && inner != outer) { inner = inner->parentWidget(); }
    return inner;
}

const QWidget* topOf(const QWidget* window)
{
    while (window->parentWidget()) { window = window->parentWidget(); }
    return window;
}

/** Without the "&" before the letter of a key. */
QString plain(const QString& text)
{
    QString said;
    for (qsizetype i = 0; i < text.size(); ++i)
    {
        if (text.at(i) == u'&' && ++i == text.size()) { break; }
        said.append(text.at(i));
    }
    return said;
}

/** A question has to be answered before anybody can click in this window. Qt knows, and does not say. */
bool waitsForAnswer(const QWidget* window)
{
    // Pages ask when they like, so there can be several. The latest never waits for the others, or nobody could answer any.
    const QWidget* const latest = QApplication::activeModalWidget();
    if (!latest || isWithin(window, latest)) { return false; }
    const QWidgetList all = QApplication::topLevelWidgets();
    return std::ranges::any_of(all, [window](const QWidget* question)
    {
        return question->isVisible() && question->isModal() && !isWithin(window, question)
            && (topOf(question) == topOf(window) || (question->windowModality() == Qt::ApplicationModal && !window->isModal()));
    });
}

/** A button, a switch or one of several to choose from. */
class ButtonInterface : public QAccessibleWidget
{
public:
    explicit ButtonInterface(QAbstractButton* button) : QAccessibleWidget(button)
    {
#ifdef Q_OS_WIN
        // Of one among several Windows wants to hear that it was chosen. Its mark alone is told only of a check box (Qt 6.12.1).
        if (!qobject_cast<QRadioButton*>(button)) { return; }
        QObject::connect(button, &QAbstractButton::toggled, button, [button](bool on)
        {
            QAccessibleEvent chosen(button, QAccessible::SelectionAdd); // Selection alone Qt does not pass on there.
            if (on) { QAccessible::updateAccessibility(&chosen); }
        });
#endif
    }

    QAccessible::Role role() const override
    {
        if (painted().isText) { return QAccessible::StaticText; }
        // Also where the choice and not Qt sees to it that only one is chosen.
        if (qobject_cast<const QRadioButton*>(&button())) { return QAccessible::RadioButton; }
        return button().isCheckable() ? QAccessible::CheckBox : QAccessible::Button;
    }

    QString text(QAccessible::Text kind) const override
    {
        QString text = QAccessibleWidget::text(kind);
        if (kind == QAccessible::Name && button().accessibleName().isEmpty()) { text = plain(button().text()); }
        if (kind == QAccessible::Accelerator) { text = (state().defaultButton ? QKeySequence(Qt::Key_Enter) : QKeySequence::mnemonic(button().text())).toString(QKeySequence::NativeText); }
        // Without a description it is the tooltip, which often says the name once more.
        if (kind == QAccessible::Description && text == this->text(QAccessible::Name)) { text.clear(); }
        return text;
    }

    QAccessible::State state() const override
    {
        QAccessible::State state = QAccessibleWidget::state();
        const Painted more = painted();
        state.disabled = !isUseful(button()) && !more.isText;
        state.focusable = state.focusable && !more.isText;
        state.checkable = button().isCheckable() || more.isOn.has_value();
        state.checked = button().isChecked() || more.isOn.value_or(false);
        state.pressed = button().isDown();
        state.expandable = more.isOpen.has_value();
        state.expanded = more.isOpen.value_or(false);
        state.collapsed = !more.isOpen.value_or(true);
        const auto* const command = qobject_cast<const QPushButton*>(&button());
        state.defaultButton = command && command->isDefault();
        return state;
    }

    QStringList actionNames() const override
    {
        QStringList names = QAccessibleWidget::actionNames();
        if (!isUseful(button())) { return names; }
        if (painted().isOpen.has_value()) { names.prepend(showMenuAction()); }
        names.prepend(state().checkable ? toggleAction() : pressAction());
        return names;
    }

    void doAction(const QString& name) override
    {
        const bool isClick = name == pressAction() || name == toggleAction() || (name == showMenuAction() && painted().isOpen.has_value());
        if (!isClick) { QAccessibleWidget::doAction(name); return; }
        // Not at once: whoever asks for it would have to wait until a question that comes of it has been answered.
        QMetaObject::invokeMethod(&button(), [button = &button()]
        {
            if (button->isVisible() && isUseful(*button) && !waitsForAnswer(button->window())) { button->click(); }
        }, Qt::QueuedConnection);
    }

private:
    QAbstractButton& button() const { return static_cast<QAbstractButton&>(*widget()); }

    Painted painted() const
    {
        const auto* const ours = qobject_cast<const ShellButton*>(&button());
        return ours ? ours->painted() : Painted();
    }

    static bool isUseful(const QAbstractButton& button)
    {
        const auto* const ours = qobject_cast<const ShellButton*>(&button);
        return ours ? ours->isUseful() : button.isEnabled();
    }
};

/** An entry of a menu that has a mark. Windows offers to turn it, and Qt's own answers only to a press (6.12.1). */
class MarkedEntryInterface : public QAccessibleObject, public QAccessibleActionInterface
{
public:
    MarkedEntryInterface(QAction* entry, QMenu* menu) : QAccessibleObject(entry), m_menu(menu) {}

    bool isValid() const override { return QAccessibleObject::isValid() && m_menu; }
    void* interface_cast(QAccessible::InterfaceType type) override
    {
        return type == QAccessible::ActionInterface ? static_cast<QAccessibleActionInterface*>(this) : nullptr;
    }
    QWindow* window() const override { return m_menu ? m_menu->windowHandle() : nullptr; }
    QRect rect() const override { return m_menu ? m_menu->actionGeometry(&entry()).translated(m_menu->mapToGlobal(QPoint(0, 0))) : QRect(); }
    QAccessibleInterface* parent() const override { return QAccessible::queryAccessibleInterface(m_menu); }
    QAccessibleInterface* child(int) const override { return nullptr; }
    int childCount() const override { return 0; }
    int indexOfChild(const QAccessibleInterface*) const override { return -1; }
    QAccessible::Role role() const override { return QAccessible::MenuItem; }

    QString text(QAccessible::Text kind) const override
    {
        if (kind == QAccessible::Name) { return plain(entry().text()); }
        return kind == QAccessible::Accelerator ? entry().shortcut().toString(QKeySequence::NativeText) : QString();
    }

    QAccessible::State state() const override
    {
        QAccessible::State state;
        state.invisible = !isShown();
        state.focused = m_menu && m_menu->activeAction() == &entry();
        state.disabled = !entry().isEnabled();
        state.checkable = true;
        state.checked = entry().isChecked();
        return state;
    }

    QStringList actionNames() const override { return entry().isEnabled() ? QStringList { pressAction(), toggleAction() } : QStringList(); }
    QStringList keyBindingsForAction(const QString&) const override { return {}; }
    void doAction(const QString& name) override
    {
        if (isShown() && actionNames().contains(name)) { entry().trigger(); }
    }

private:
    QAction& entry() const { return static_cast<QAction&>(*object()); }
    bool isShown() const { return m_menu && m_menu->isVisible() && entry().isVisible(); }

    QPointer<QMenu> m_menu;
};

QAccessibleInterface* make(const QString& name, QObject* object)
{
    auto* const button = qobject_cast<QAbstractButton*>(object);
    // A tool button has an action and a menu, and is only in dialogs of Qt's own.
    if (button && !qobject_cast<QToolButton*>(button)) { return new ButtonInterface(button); }
    if (auto* const menu = qobject_cast<QMenu*>(object); menu && name == QLatin1StringView(menu->metaObject()->className()))
    {
        // Qt shuts it for a click and for a key, but not for this kind of press.
        QObject::connect(menu, &QMenu::triggered, menu, &QWidget::close);
        return nullptr;
    }
    if (auto* const entry = qobject_cast<QAction*>(object); entry && entry->isCheckable() && !entry->menu())
    {
        const QObjectList places = entry->associatedObjects();
        const auto menu = std::ranges::find_if(places, [](QObject* place) { return qobject_cast<QMenu*>(place); });
        return menu == places.end() ? nullptr : new MarkedEntryInterface(entry, static_cast<QMenu*>(*menu));
    }
    // Qt asks for each class of the object, its own first.
    for (const QMetaObject* one : { &Layers::staticMetaObject, &MainWindow::staticMetaObject, &PanelRow::staticMetaObject })
    {
        if (name == QLatin1StringView(one->className()) && object->isWidgetType()) { return new LayersInterface(static_cast<QWidget*>(object)); }
    }
    return nullptr;
}

} // namespace

void tell(QWidget& button, Change change)
{
    if (!QAccessible::isActive()) { return; }
    QAccessible::State changed;
    switch (change)
    {
    case Change::Useful: changed.disabled = true; break;
    case Change::Open: changed.expanded = true; break;
    case Change::On: changed.checked = true; break;
    }
    QAccessibleStateChangeEvent event(&button, changed);
    QAccessible::updateAccessibility(&event);
}

void install()
{
    QAccessible::installFactory(make);                      // Qt keeps each one once.
}

} // namespace hub::accessible
