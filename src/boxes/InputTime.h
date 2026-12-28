/**
 * @file InputTime.h
 * @brief When a press or a key was made, which can be long before the program gets round to it.
 */
#pragma once

#include <QObject>

#include <limits>

namespace hub
{

/**
 * The desktop writes the time on every press, by a clock of its own. This compares it with ours all the time: what comes
 * at once shows how far the two are apart, and what comes later than that has waited in the queue. Made once, see watch().
 */
class InputTime final : public QObject
{
    Q_OBJECT

public:
    /** Begins to compare. The sooner the better; asked again it does nothing. */
    static void watch();
    /** Milliseconds, by our clock. */
    static qint64 now();
    /** When `event`, which is being handled, was made, by our clock. As long as nothing is known about that: now. */
    static qint64 madeAt(const QEvent& event);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    using QObject::QObject;

    /** How far one of the desktop's clocks is behind ours: the least that was seen lately. */
    struct Distance
    {
        qint64 before = std::numeric_limits<qint64>::max(); ///< In the turn before this one.
        qint64 lately = std::numeric_limits<qint64>::max();
        qint64 begun = std::numeric_limits<qint64>::min() / 2; ///< This turn.
        qint64 lateness(qint64 distance, qint64 now);
    };
    Distance m_keys;                                        ///< On some desktops they have a clock for themselves.
    Distance m_pointer;
    quint64 m_stamp = 0;                                    ///< On the last one that came.
    qint64 m_madeAt = 0;
    bool m_wasKey = false;
};

} // namespace hub
