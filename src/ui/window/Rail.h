/**
 * @file Rail.h
 * @brief The default rail: the apps, "+" right below the last one, the gear at the foot.
 */
#pragma once

#include "ui/Views.h"
#include "ui/window/RailScroll.h"

namespace hub
{

class Rail : public RailView
{
    Q_OBJECT

public:
    Rail(HubActions& actions, QWidget* parent);

    void render(const HubSnapshot& snapshot) override;
    void setPanelOpen(bool open) override;
    int scrollPosition() const override { return m_apps->scrollPosition(); }
    void setScrollPosition(int position) override { m_apps->setScrollPosition(position); }
    void focusOpenApp() override { m_apps->list().focusOpenApp(); }

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    class Sign;
    void place();

    RailScroll* m_apps;                                     // Children, owned by Qt's parent link.
    Sign* m_add;
    Sign* m_settings;
};

} // namespace hub
