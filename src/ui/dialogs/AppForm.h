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

class AppFormSheet : public AppFormView
{
    Q_OBJECT

public:
    explicit AppFormSheet(QWidget* parent);
    void render(const AppForm& form) override;
    AppForm form() const override;

private:
    class Picture;
    void showPictures();

    AppForm m_form;                                         ///< As rendered last; the fields hold what is newer.
    bool m_rendering = false;                               ///< Our own changes are not the user's.
    QString m_ownPicture;                                   ///< What the last, extra picture shows. Empty: there is none.
    Label* m_title;                                         // Children, owned by Qt's parent link.
    Input* m_name;
    Label* m_nameProblem;
    Input* m_address;
    Label* m_addressMessage;
    QButtonGroup* m_pictures;
    QGridLayout* m_pictureGrid;
    Label* m_pictureProblem;
    SwitchRow* m_enabled;
    Label* m_builtIn;
    Label* m_problem;
    TextButton* m_remove;
    TextButton* m_save;
};

} // namespace hub
