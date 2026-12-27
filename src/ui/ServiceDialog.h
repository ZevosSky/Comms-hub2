/**
 * @file ServiceDialog.h
 * @brief Add or edit an app: name, address, visibility and icon. Exists only while it is open.
 */
#pragma once

#include "ui/HubUi.h"

#include <QDialog>

class QButtonGroup;
class QCheckBox;
class QGridLayout;
class QLabel;
class QLineEdit;
class QPushButton;

namespace hub
{

class ServiceDialog : public QDialog
{
    Q_OBJECT

public:
    /** `existing` null: a new app. Opens with open(), never exec(); deletes itself when closed. */
    ServiceDialog(HubActions& actions, const ServiceRow* existing, QWidget* parent);

    /** Closes the dialog when the app it edits is gone. */
    void render(const HubSnapshot& snapshot);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    void buildFields(QWidget* parent);
    void buildIcons(QWidget* parent);
    void addIconChoice(const QString& icon, const QString& label, const QString& file);
    void pickIconFile();
    void useIconFile(const QString& path);
    void validate();                 ///< Refreshes the inline messages and the Save button.
    void submit();
    bool isValid() const;

    HubActions& m_actions;
    Service m_original;              ///< Empty id: a new app.
    QString m_icon;                  ///< Chosen icon, in ServiceDraft::icon form.
    QString m_iconFile;              ///< Picked picture, or empty.
    bool m_nameTouched = false;
    bool m_addressTouched = false;

    // Children, owned by Qt's parent link.
    QLineEdit* m_name = nullptr;
    QLabel* m_nameMessage = nullptr;
    QLineEdit* m_address = nullptr;
    QLabel* m_addressMessage = nullptr;
    QCheckBox* m_enabled = nullptr;
    QButtonGroup* m_icons = nullptr;
    QGridLayout* m_iconGrid = nullptr;
    QLabel* m_iconMessage = nullptr;
    QLabel* m_error = nullptr;
    QPushButton* m_save = nullptr;
};

} // namespace hub
