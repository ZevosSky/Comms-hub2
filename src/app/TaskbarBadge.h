/**
 * @file TaskbarBadge.h
 * @brief The unread total on the taskbar or dock icon.
 *
 * Windows: an overlay on every taskbar button of the app, which Qt draws and also puts on buttons that come later (the
 * dock's, or all of them after Explorer was restarted). Linux: the com.canonical.Unity.LauncherEntry signal, which
 * Ubuntu's dock and KDE's task manager read; other desktops ignore it.
 */
#pragma once

#include <QObject>

namespace hub
{

class TaskbarBadge : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;
    ~TaskbarBadge() override;

    void setCount(int count);

private:
    int m_count = 0;
};

} // namespace hub
