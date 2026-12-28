/**
 * @file MemoryWatch.h
 * @brief Notices when the computer runs short of memory. Neither engine tells, and Linux would end a program instead.
 */
#pragma once

#include <QObject>
#include <QTimer>

#include <functional>

namespace hub
{

/** In bytes. 0: unknown. */
struct SystemMemory
{
    qint64 total = 0;
    qint64 available = 0; ///< What programs can still get, files that are only kept for speed included.
};

SystemMemory systemMemory();

/** Less than a tenth is left, or less than 1 GB where a tenth would be more. */
bool isShort(const SystemMemory& memory);

class MemoryWatch : public QObject
{
    Q_OBJECT

public:
    using Reader = std::function<SystemMemory()>;

    /** Looks every `checkMs`, and more often while the memory is short. */
    MemoryWatch(Reader read, int checkMs, QObject* parent = nullptr);

    /** False: there is nothing that could be given back, so nothing is looked at. */
    void setActive(bool active);
    bool isActive() const { return m_timer.isActive(); }

signals:
    void ranShort(); ///< At every look until there is enough again.

private:
    void look();

    Reader m_read;
    int m_checkMs;
    QTimer m_timer;
};

} // namespace hub
