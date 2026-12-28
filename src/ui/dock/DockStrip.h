/**
 * @file DockStrip.h
 * @brief The default strip of the open dock: the rail, small, and at its foot the sign that moves the dock to the next corner.
 *        Everything else the dock can do stands in the bar beside it.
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

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    void place();

    RailScroll* m_apps;                                     // Children, owned by Qt's parent link.
    SignButton* m_corner;
};

} // namespace hub
