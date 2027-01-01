/**
 * @file OpeningGate.h
 * @brief While a new canvas of the engine is on its way to its first picture, no other canvas takes one: both at once can stop the program for ever.
 *
 * The engine keeps its canvases in one table with one lock. Where it draws with a graphics card and cannot share the card's memory with
 * Qt, above all with Nvidia's own driver, the main thread takes a picture like this: it locks the table for reading, gives the engine's
 * graphics thread a small task and waits for it. If that thread is about to enter another canvas in the table, it waits for the lock,
 * and the task behind it never runs.
 *
 * A canvas is entered once, just before its first picture, and it has none before it is shown. So from the moment it is shown until the
 * engine hands that picture over, the others keep the picture they have. When a canvas goes, the main thread waits for the graphics
 * thread as well, but without the lock.
 *
 * They wait no longer than five seconds. A computer on which a first picture takes more than that can still freeze; then platform/FreezeWatch.h
 * has to help.
 *
 * From outside nobody can tell whether the engine shares the memory. Where it does, the others stand still just as long, for nothing.
 */
#pragma once

#include <QDeadlineTimer>
#include <QEvent>
#include <QObject>
#include <QPointer>
#include <QQuickWidget>
#include <QTimer>

#include <vector>

namespace hub
{

/** Made once, by the engine, and not when Qt draws without a graphics card: nobody waits for anybody there. */
class OpeningGate final : public QObject
{
    Q_OBJECT

public:
    OpeningGate();
    ~OpeningGate() override;

    /** This canvas must not draw now. Whoever makes one draw without being asked by Qt has to look here first. */
    static bool holds(const QQuickWidget& canvas);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct Opening
    {
        QPointer<QQuickWidget> canvas;
        QDeadlineTimer limit;
    };
    struct Late
    {
        QPointer<QQuickWidget> canvas;
        QEvent::Type type = QEvent::None;
    };

    static void begin(QQuickWidget& canvas);
    static void pictureCame(const QObject& item);
    void putOff(QQuickWidget& canvas, QEvent::Type type);
    void catchUp();

    static inline std::vector<Opening> s_openings;          ///< Shown, and without a picture so far.
    std::vector<Late> m_late;                               ///< What a canvas has not been told yet, because it draws at once then.
    QTimer m_again { this };                                ///< Runs while there is any.
};

} // namespace hub
