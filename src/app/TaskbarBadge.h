/**
 * @file TaskbarBadge.h
 * @brief The unread total on the taskbar or dock icon.
 *
 * Windows: an overlay icon on the main window's button. Linux: the com.canonical.Unity.LauncherEntry signal, which
 * Ubuntu's dock and KDE's task manager read; other desktops ignore it.
 */
#pragma once

#include <QObject>

#include <memory>

class QWidget;

namespace hub
{

class TaskbarBadge : public QObject
{
    Q_OBJECT

public:
    explicit TaskbarBadge(QObject* parent = nullptr);
    ~TaskbarBadge() override;

    void setCount(int count);
    /** Windows shows the badge on this window's button, which only exists while the window is shown: call it again then. */
    void setWindow(QWidget* window);

private:
    void apply();

    struct Private;
    std::unique_ptr<Private> d;
};

} // namespace hub
