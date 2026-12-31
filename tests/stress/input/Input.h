/**
 * @file Input.h
 * @brief The mouse and the keyboard. Two of the three ways go through the system, so that grabs, focus and the window
 *        manager take part; the third puts the events straight into Qt, for long runs without a desktop.
 */
#pragma once

#include <QList>
#include <QPoint>
#include <QRect>
#include <QRegion>
#include <QString>
#include <QWindow>

#include <atomic>
#include <memory>
#include <optional>
#include <thread>

namespace stress
{

/** A window on the screen, of whichever program. */
struct ScreenWindow
{
    QString program {};                                     ///< "explorer.exe", or empty when the system does not tell.
    QString kind {};                                        ///< The system's word for it. "Shell_TrayWnd" is the taskbar.
    QString title {};
    QRect place {};                                         ///< With its frame.
    bool isOurs = false;
    bool isInFront = false;                                 ///< It has the keyboard.
    bool isAlwaysOnTop = false;                             ///< Windows only, as the next.
    QString owner {};                                       ///< The title of the window that this one belongs to.
    QString told() const;                                   ///< In one line, for the trace.
};

/** A window of ours that lies in another one, as a page does on Windows. */
struct InnerWindow
{
    QRect place {};                                         ///< In the window around it, both in the system's own pixels.
    WId around = 0;
    QString aroundTold {};                                  ///< Its kind and title, for the trace.
    bool isSeen = false;
};

/** What moves something is called from the player's thread only, questions from the one of the windows. Points are pixels of the whole desktop. */
class Input
{
public:
    virtual ~Input() = default;

    virtual QString name() const = 0;
    virtual void move(QPoint to) = 0;
    virtual void button(int number, bool down) = 0;         ///< 1 left, 2 middle, 3 right.
    virtual void wheel(int notches, bool sideways) = 0;     ///< Positive: up, or to the left.
    /** `repeat`: the key is held and says so again. Where the system does that itself, nothing is sent. */
    virtual void key(int qtKey, bool down, bool repeat) = 0;
    virtual void finish() {}                                ///< Returns when the system has got everything.

    /** Where other windows, also those of other programs, lie over this one: in its own coordinates. Nothing: not known. */
    virtual std::optional<QRegion> above(const QWindow& window) const { Q_UNUSED(window); return std::nullopt; }
    /** Where the system has the upper left corner of what is in this window, in its own pixels. Nothing: not known. */
    virtual std::optional<QPoint> corner(const QWindow& window) const { Q_UNUSED(window); return std::nullopt; }
    /** What the system itself says about a window within one of ours. Nothing: not known, or it lies in none. */
    virtual std::optional<InnerWindow> inner(const QWindow& window) const { Q_UNUSED(window); return std::nullopt; }
    /** Everything that is on the screen, the uppermost first. Empty: not known. */
    virtual QList<ScreenWindow> windows() const { return {}; }
    /** The window of another program that gets a press there. Nothing: it is one of ours, or nobody knows. */
    virtual std::optional<ScreenWindow> strangerAt(QPoint point) const { Q_UNUSED(point); return std::nullopt; }
    /** The window of another program that has the keyboard. Nothing: it is one of ours, or nobody knows. */
    virtual std::optional<ScreenWindow> strangerInFront() const { return std::nullopt; }
    /** Gets this window in front of those of other programs, as its button in the taskbar does. For the thread of the windows. */
    virtual void fetch(const QWindow& window) const { Q_UNUSED(window); }
    /** "the pointer" or "the keyboard" when a program holds it for itself alone. Asks by trying to take it. */
    virtual QString grabbed() const { return {}; }

    /** XTEST or SendInput. Null, with a reason, where there is neither. */
    static std::unique_ptr<Input> ofSystem(QString* problem);
    static std::unique_ptr<Input> inProcess();
};

/** One movement of a hand, and when it comes. */
struct Beat
{
    enum class Kind { Move, Press, Release, Wheel, WheelSideways, KeyDown, KeyRepeat, KeyUp };

    int at = 0;                                             ///< Milliseconds from the start of the step.
    Kind kind = Kind::Move;
    QPoint point {};
    int detail = 0;                                         ///< The button, the notches or Qt's number of the key.
};

/**
 * Plays beats from a thread of its own. A person does not wait until a busy program is ready for the next click, so this
 * does not either: the presses then stand in the queue, as they would.
 */
class Player
{
public:
    explicit Player(std::unique_ptr<Input> input);
    ~Player();
    Player(const Player&) = delete;
    Player& operator=(const Player&) = delete;

    const Input& input() const { return *m_input; }
    void play(const QList<Beat>& beats);                    ///< Not while another one is played.
    bool isPlaying() const { return m_playing; }

private:
    void stop();

    std::unique_ptr<Input> m_input;
    std::thread m_thread;
    std::atomic<bool> m_playing = false;
    std::atomic<bool> m_ends = false;
};

} // namespace stress
