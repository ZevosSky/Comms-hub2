/**
 * @file Questions.cpp
 * @brief See Questions.h.
 */
#include "ui/dialogs/Questions.h"

#include "boxes/Box.h"
#include "ui/Format.h"
#include "ui/controls/Rows.h"

namespace hub
{

void askToRemove(QWidget* parent, HubActions& actions, const Service& service)
{
    auto* box = new Box(QStringLiteral("Remove app"), QStringLiteral("Remove ") + format::singleLine(service.name, 80) + u'?',
                        QStringLiteral("It leaves the rail on this device."), { QStringLiteral("Cancel"), QStringLiteral("Remove") }, parent);
    box->setAttribute(Qt::WA_DeleteOnClose);
    auto* wipe = new SwitchRow(QStringLiteral("Also delete its sign-in data and cache"), false, box);
    box->setCheckBox(wipe);
    QObject::connect(box, &Box::finished, box, [&actions, wipe, id = service.id](int answer) { if (answer == 1) { actions.removeService(id, wipe->isChecked()); } });
    box->open();
}

void askForName(QWidget* parent, const Folder& folder, QObject* context, const std::function<void(const QString&)>& then)
{
    auto* box = new TextBox(QStringLiteral("Rename folder"), QStringLiteral("Name of the folder"), QStringLiteral("Without one it has the names of its apps."),
                            folder.name, { QStringLiteral("Cancel"), QStringLiteral("Save") }, parent);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setDefault(1);
    QObject::connect(box, &Box::finished, context, [box, then](int answer) { if (answer == 1) { then(box->value()); } });
    box->open();
}

} // namespace hub
