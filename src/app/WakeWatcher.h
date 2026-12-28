/**
 * @file WakeWatcher.h
 * @brief Says when it is worth trying failed pages again: the PC woke up, or the network came back.
 */
#pragma once

#include <QAbstractNativeEventFilter>
#include <QObject>
#include <QTimer>

namespace hub
{

class WakeWatcher : public QObject, public QAbstractNativeEventFilter
{
    Q_OBJECT

public:
    explicit WakeWatcher(QObject* parent = nullptr);
    ~WakeWatcher() override;

    bool nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result) override;

signals:
    void retryWorthwhile();

private slots:
    void onPrepareForSleep(bool goingToSleep);

private:
    QTimer m_settling; ///< The network usually needs a few seconds after a resume, and may come and go for a while.
};

} // namespace hub
