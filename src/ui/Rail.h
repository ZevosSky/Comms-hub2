/**
 * @file Rail.h
 * @brief The narrow left column of the main window: brand, apps, add button, settings button.
 */
#pragma once

#include "ui/Controls.h"
#include "ui/ServiceList.h"

namespace hub
{

class Rail : public QWidget
{
    Q_OBJECT

public:
    Rail(HubActions& actions, QWidget* parent);
    void render(const HubSnapshot& snapshot);
    void setSidebarOpen(bool open);

signals:
    void addRequested();
    void editRequested(const QString& id);
    void settingsToggled();

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    // Children, owned by Qt's parent link.
    ServiceList* m_list;
    IconButton* m_settings;
};

} // namespace hub
