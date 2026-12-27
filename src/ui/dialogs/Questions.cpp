/**
 * @file Questions.cpp
 * @brief See Questions.h.
 */
#include "ui/dialogs/Questions.h"

#include "ui/Format.h"
#include "ui/controls/Rows.h"

#include <QMessageBox>

namespace hub
{

void askToRemove(QWidget* parent, HubActions& actions, const Service& service)
{
    auto* box = new QMessageBox(parent);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setOption(QMessageBox::Option::DontUseNativeDialog); // A native box may read the app's name as markup.
    box->setWindowTitle(QStringLiteral("Remove app"));
    box->setTextFormat(Qt::PlainText);
    box->setText(QStringLiteral("Remove ") + format::singleLine(service.name, 80) + u'?');
    // Only fixed wording here: Qt gives this label no way to turn rich text off.
    box->setInformativeText(QStringLiteral("It leaves the rail on this device."));
    auto* wipe = new SwitchRow(QStringLiteral("Also delete its sign-in data and cache"), false, box);
    box->setCheckBox(wipe);
    QPushButton* remove = box->addButton(QStringLiteral("Remove"), QMessageBox::AcceptRole);
    QPushButton* cancel = box->addButton(QStringLiteral("Cancel"), QMessageBox::RejectRole);
    box->setDefaultButton(cancel);
    box->setEscapeButton(cancel);
    QObject::connect(remove, &QPushButton::clicked, box, [&actions, wipe, id = service.id] { actions.removeService(id, wipe->isChecked()); });
    box->open();
}

} // namespace hub
