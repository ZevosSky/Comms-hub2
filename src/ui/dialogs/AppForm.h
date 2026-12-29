/**
 * @file AppForm.h
 * @brief The default picture of the dialog for an app: labels at the left, fields at the right, buttons at the foot.
 */
#pragma once

#include "ui/Views.h"
#include "ui/controls/Button.h"
#include "ui/controls/Input.h"
#include "ui/controls/Rows.h"
#include "ui/controls/Text.h"

class QButtonGroup;
class QGridLayout;

namespace hub
{

/** What a theme may set, in pixels. As it stands here it is the default's. */
struct AppFormLook
{
    int width = 520;
    QMargins margins { 16, 16, 16, 20 };                    ///< Less than the texts keep: a switch's row and the closing sign reach further out.
    int title = 4;                                          ///< From there down to the title.
    int labels = 98;
    int fieldGap = 12;
    int picture = 44;                                       ///< Of one to choose, with its ground; the picture itself; the ground's corners.
    int icon = 32;
    double pictureRadius = 13;
    int own = 8;                                            ///< From the pictures to the command below them.
    int enabled = 14;                                       ///< Above the switch.
    int foot = 22;                                          ///< Above the buttons, and between them.
    int buttonGap = 8;
    ButtonLook buttons = ButtonLook::Large;                 ///< Of all but the main one.
};

class AppFormSheet : public AppFormView
{
    Q_OBJECT

public:
    AppFormSheet(const AppFormLook& look, QWidget* parent);
    void render(const AppForm& form) override;
    AppForm form() const override;

private:
    class Picture;
    void showPictures();
    void takeFocus();

    const AppFormLook m_look;
    AppForm m_form;                                         ///< As rendered last; the fields hold what is newer.
    bool m_rendering = false;                               ///< Our own changes are not the user's.
    QString m_ownPicture;                                   ///< What the last, extra picture shows. Empty: there is none.
    Label* m_title;                                         // Children, owned by Qt's parent link.
    Input* m_name;
    Label* m_nameMessage;
    Input* m_address;
    Label* m_addressMessage;
    QButtonGroup* m_pictures;
    QGridLayout* m_pictureGrid;
    Label* m_pictureProblem;
    SwitchRow* m_enabled;
    Label* m_builtIn;
    Label* m_problem;
    TextButton* m_back;                                     ///< In the place of m_remove, for a new app.
    TextButton* m_remove;
    TextButton* m_save;
};

} // namespace hub
