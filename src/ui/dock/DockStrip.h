/**
 * @file DockStrip.h
 * @brief The default strip of the open dock: the rail, small, and three signs at its foot.
 */
#pragma once

#include "ui/Views.h"
#include "ui/window/RailScroll.h"

namespace hub
{

struct DockStripLook
{
    int alert = 0;                                          ///< Side of the red mark of a failure. 0: a sign like the others.
};

class DockStrip : public DockStripView
{
    Q_OBJECT

public:
    DockStrip(const DockStripLook& look, HubActions& actions, QWidget* parent);
    void render(const HubSnapshot& snapshot) override { m_apps->list().render(snapshot); }
    void setProblem(const QString& text) override;

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    class Problem;
    void place();

    RailScroll* m_apps;                                     // Children, owned by Qt's parent link.
    SignButton* m_problem;
    QVector<SignButton*> m_signs;                           ///< From top to bottom.
};

} // namespace hub
