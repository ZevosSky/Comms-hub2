/**
 * @file ScreenWatch.h
 * @brief Says when the arrangement of the screens has changed, on every system the same way. HubApp owns the only one, and
 *        no other class listens to the screens.
 *
 * No timer runs while nothing changes.
 */
#pragma once

#include "core/Home.h"

#include <QAbstractNativeEventFilter>
#include <QObject>
#include <QTimer>

class QScreen;

namespace hub
{

class ScreenWatch : public QObject, private QAbstractNativeEventFilter
{
    Q_OBJECT

public:
    ScreenWatch();
    ~ScreenWatch() override;

    static QList<ScreenArea> screens();                     ///< As they are now, the main one first.
    static ScreenId idOf(const QScreen& screen);            ///< What the settings remember it by.
    static QScreen* find(const ScreenId& wanted);           ///< Null while it is not there.
    bool isSettled() const { return !m_settle.isActive(); }

signals:
    /** At once, before Qt moves the windows that are still on it to another screen. */
    void leaving(QScreen* screen);
    /** At most once per round of the event loop: for windows that this program alone places (dock, a page in full screen). */
    void changed();
    /** Once, when nothing has changed for a while: for windows that belong to the user. */
    void settled();

private:
    void watch(QScreen* screen);
    void note();
    bool nativeEventFilter(const QByteArray& type, void* message, qintptr* result) override;

    QTimer m_now;
    QTimer m_settle;
};

} // namespace hub
