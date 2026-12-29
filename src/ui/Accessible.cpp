/**
 * @file Accessible.cpp
 * @brief See Accessible.h.
 */
#include "ui/Accessible.h"

#include "ui/Windows.h"

#include <QAccessible>
#include <QAccessibleWidget>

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

QAccessibleInterface* make(const QString& name, QObject* object)
{
    // Qt asks for each class of the object, its own first.
    const bool isLayers = name == QLatin1StringView(Layers::staticMetaObject.className()) || name == QLatin1StringView(MainWindow::staticMetaObject.className());
    return isLayers && object->isWidgetType() ? new LayersInterface(static_cast<QWidget*>(object)) : nullptr;
}

} // namespace

void install()
{
    QAccessible::installFactory(make);                      // Qt keeps each one once.
}

} // namespace hub::accessible
