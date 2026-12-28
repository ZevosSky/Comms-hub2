/**
 * @file ServiceDialog.h
 * @brief Add or edit an app. Exists only while it is open.
 *
 * A new app takes two steps: first one says which, then comes the form, filled in. Editing begins with the form.
 *
 * It owns both, that is every value, message and rule. The views that draw them are the theme's and are made again when the
 * look changes, so nothing the user typed is lost.
 */
#pragma once

#include "boxes/Sheet.h"
#include "ui/Views.h"

#include <QDeadlineTimer>

#include <memory>
#include <optional>

namespace hub
{

class ServiceDialog : public Sheet
{
    Q_OBJECT

public:
    static constexpr int Apart = 24;                        ///< From the upper and lower edge of what it stands over.

    /** `id` empty: a new app. `room`: how high the first step may be. Opens with open(), never exec(); deletes itself when closed. */
    ServiceDialog(HubActions& actions, const HubSnapshot& snapshot, const QString& id, int room, QWidget* parent);

    /** Shows hidden and added apps as they are now. Closes the dialog when the app it edits is gone. */
    void render(const HubSnapshot& snapshot);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override; ///< Of what has the keyboard just after a step.
    void mousePressEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    bool isPicking() const { return m_pickerView != nullptr; }
    void makePicker();
    void makeForm();
    void change(bool toForm);                               ///< To the other step.
    void look();                                            ///< What is typed in the first step has changed.
    void pick(int index);
    void takeOver();                                        ///< What the form's view holds now, and what it means for the messages.
    void validate();
    void pickPicture();
    void usePicture(const QString& path);
    void submit();

    HubActions& m_actions;
    HubSnapshot m_snapshot;                                 ///< For the first step.
    Service m_original;                                     ///< Empty id: a new app.
    AppPicker m_picker;
    AppForm m_form;
    std::optional<picker::Row> m_begun;                     ///< What m_form was begun with: picked again, it goes on where it was left.
    bool m_nameTouched = false;
    bool m_addressTouched = false;
    QDeadlineTimer m_settling;                              ///< Just after a step: the second click of a double click means nothing here.
    std::unique_ptr<AppPickerView> m_pickerView;            ///< One of the two.
    std::unique_ptr<AppFormView> m_view;
};

} // namespace hub
