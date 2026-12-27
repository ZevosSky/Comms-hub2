/**
 * @file DockStrip.h
 * @brief The default strip of the open dock: the rail, small, and three signs at its foot.
 */
#pragma once

#include "ui/Views.h"
#include "ui/window/RailScroll.h"

namespace hub
{

class DockStrip : public DockStripView
{
    Q_OBJECT

public:
    DockStrip(HubActions& actions, QWidget* parent);
    void render(const HubSnapshot& snapshot) override { m_apps->list().render(snapshot); }
    void setProblem(const QString& text) override;

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    void place();

    RailScroll* m_apps;                                     // Children, owned by Qt's parent link.
    SignButton* m_problem;
    QVector<SignButton*> m_signs;                           ///< From top to bottom.
};

} // namespace hub
