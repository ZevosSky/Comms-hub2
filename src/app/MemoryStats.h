/**
 * @file MemoryStats.h
 * @brief Memory used by each app and by the shell. Sampled only while someone looks, and never on the UI thread.
 */
#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QThreadPool>
#include <QTimer>

#include <functional>

namespace hub
{

/** Private memory of one process in bytes, or -1 when it is gone or may not be read.
 *  Linux: proportional share from smaps_rollup, else resident minus shared. Windows: private working set. */
qint64 processMemory(qint64 processId);

struct MemoryRequest
{
    QHash<QString, QList<qint64>> services; ///< Renderer processes per service id.
    QList<qint64> shared;                   ///< Browser, GPU and network processes.
};

struct MemorySample
{
    QHash<QString, qint64> services;
    qint64 total = -1;
    qint64 shell = -1;                      ///< Everything that belongs to no page.
};

/** Adds everything up. A process shared by two apps counts for both of them, but once in the total. */
MemorySample measureMemory(const MemoryRequest& request, qint64 ownProcessId, const std::function<qint64(qint64)>& read);

class MemoryStats : public QObject
{
    Q_OBJECT

public:
    using Source = std::function<MemoryRequest()>;

    explicit MemoryStats(Source source, QObject* parent = nullptr);
    ~MemoryStats() override;

    enum class Watched { No, Aside, Closely }; ///< Aside: the figures are in view while another program is in use.
    /** How often it measures. At once when somebody begins to look, or looks more closely than before. */
    void watch(Watched watched);
    /** An app has come or gone: the next look is due within 5 seconds, however seldom they are. */
    void changed();

signals:
    void sampled(const hub::MemorySample& sample);

private:
    void sample();

    Source m_source;
    QTimer m_timer;
    int m_interval = 0; ///< From one look to the next. The one that is due may come sooner.
    QThreadPool m_pool; ///< One thread, only alive while sampling.
    bool m_running = false;
};

} // namespace hub
