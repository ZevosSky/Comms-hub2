/**
 * @file Sidebar.h
 * @brief The settings panel: the selected app, all apps, then the global settings. Exists only while it is open.
 */
#pragma once

#include "ui/Controls.h"
#include "ui/HubUi.h"

#include <QScrollArea>
#include <QVector>

#include <functional>

class QSpinBox;
class QVBoxLayout;

namespace hub
{

class AppRow;

class Sidebar : public QScrollArea
{
    Q_OBJECT

public:
    Sidebar(HubActions& actions, QWidget* parent);
    void render(const HubSnapshot& snapshot);

signals:
    void editRequested(const QString& id);

private:
    void buildThisApp(QVBoxLayout* column);
    void buildApps(QVBoxLayout* column);
    void buildSettings(QVBoxLayout* column);
    void renderThisApp();
    void renderApps();
    void renderSettings();
    void move(int direction);
    /** Changes one field of the current settings, so an unrelated change made meanwhile is never undone. */
    void change(const std::function<void(Settings&)>& edit);
    const ServiceRow* active() const;

    HubActions& m_actions;
    HubSnapshot m_snapshot;      ///< Implicitly shared with the caller's copy.

    // Children, owned by Qt's parent link.
    QWidget* m_appContent = nullptr;
    QLabel* m_noApp = nullptr;
    ElidedLabel* m_chip = nullptr;
    ServicePicture* m_picture = nullptr;
    QLabel* m_name = nullptr;
    ElidedLabel* m_address = nullptr;
    QLabel* m_memory = nullptr;
    QWidget* m_sleepHolder = nullptr;
    SettingRow* m_keepAliveRow = nullptr;
    Switch* m_keepAlive = nullptr;
    ZoomControl* m_zoom = nullptr;
    Switch* m_alerts = nullptr;
    Switch* m_badge = nullptr;
    QPushButton* m_up = nullptr;
    QPushButton* m_down = nullptr;
    QPushButton* m_remove = nullptr;

    QLabel* m_count = nullptr;
    QVBoxLayout* m_visibleRows = nullptr;
    QVBoxLayout* m_hiddenRows = nullptr;
    QLabel* m_noneVisible = nullptr;
    QLabel* m_hiddenTitle = nullptr;
    QVector<AppRow*> m_rows;     ///< Visible apps first, then hidden ones.

    QLabel* m_total = nullptr;
    QLabel* m_totalDetail = nullptr;
    Switch* m_memorySaver = nullptr;
    SettingRow* m_sleepAfterRow = nullptr;
    Select* m_sleepAfter = nullptr;
    Switch* m_notifications = nullptr;
    Switch* m_closeToTray = nullptr;
    SettingRow* m_autostartRow = nullptr;
    Switch* m_autostart = nullptr;
    Switch* m_startMinimized = nullptr;
    Switch* m_askWhereToSave = nullptr;
    SettingRow* m_dockHeightRow = nullptr;
    QSpinBox* m_dockHeight = nullptr;
    QLabel* m_dockNote = nullptr;
    QLabel* m_installed = nullptr;
    QLabel* m_engine = nullptr;
    QLabel* m_updateStatus = nullptr;
    QLabel* m_updateMessage = nullptr;
    QPushButton* m_check = nullptr;
    QPushButton* m_openUpdate = nullptr;
};

} // namespace hub
