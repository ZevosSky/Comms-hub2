/**
 * @file WakeWatcher.h
 * @brief Says when the PC goes to sleep, and when it is worth trying failed pages again: it woke up, or the network came back.
 */
#pragma once

#include <QAbstractNativeEventFilter>
#include <QObject>
#include <QTimer>

#include <memory>

namespace hub
{

class WakeWatcher : public QObject, public QAbstractNativeEventFilter
{
    Q_OBJECT

public:
    explicit WakeWatcher(QObject* parent = nullptr);
    ~WakeWatcher() override;

    bool nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result) override;
    void letSleep();       ///< What goingToSleep() was good for is done.

signals:
    void goingToSleep();   ///< Now: Windows waits two seconds at most, Linux five. A PC that only dims its screen may not say so.
    void retryWorthwhile();

private slots:
    void onPrepareForSleep(bool sleeps);

private:
    void askForTime();

    bool m_isGoing = false;
    std::shared_ptr<void> m_time; ///< What Linux waits for before it sleeps: that nobody has this any more.
    QTimer m_settling; ///< The network usually needs a few seconds after a resume, and may come and go for a while.
};

} // namespace hub
