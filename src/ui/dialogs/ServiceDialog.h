/**
 * @file ServiceDialog.h
 * @brief Add or edit an app. Exists only while it is open.
 *
 * It owns the form, that is every value, message and rule. The view that draws it is the theme's and is made again when
 * the look changes, so nothing the user typed is lost.
 */
#pragma once

#include "ui/Views.h"
#include "ui/dialogs/Sheet.h"

#include <memory>

namespace hub
{

class ServiceDialog : public Sheet
{
    Q_OBJECT

public:
    /** `existing` null: a new app. Opens with open(), never exec(); deletes itself when closed. */
    ServiceDialog(HubActions& actions, const ServiceRow* existing, QWidget* parent);

    /** Closes the dialog when the app it edits is gone. */
    void render(const HubSnapshot& snapshot);

private:
    void makeView();
    void takeOver();                                        ///< What the view holds now, and what it means for the messages.
    void validate();
    void pickPicture();
    void usePicture(const QString& path);
    void submit();

    HubActions& m_actions;
    Service m_original;                                     ///< Empty id: a new app.
    AppForm m_form;
    bool m_nameTouched = false;
    bool m_addressTouched = false;
    std::unique_ptr<AppFormView> m_view;
};

} // namespace hub
