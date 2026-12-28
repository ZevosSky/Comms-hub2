/**
 * @file DockStrip.h
 * @brief The default strip of the open dock: the rail, small, and at its foot where the dock can go: to the next corner,
 * or back to the full window.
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
    SignButton* m_full;
};

} // namespace hub
