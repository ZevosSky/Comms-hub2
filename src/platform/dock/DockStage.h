/**
 * @file DockStage.h
 * @brief Where the dock's windows stand. The one seam between the dock and the desktops: DockUi says which windows it wants in
 *        which corner, a stage puts them there, above other windows, on every virtual desktop, under other programs' films.
 *
 * One implementation for each way a desktop has for it: wlr-layer-shell, X11, Windows. Nothing here polls and nothing is
 * raised again later: a desktop is asked once, and once more only after an event that may have taken the answer away.
 */
#pragma once

#include "platform/ScreenWatch.h"

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QRect>
#include <QScreen>
#include <QWidget>

#include <memory>

namespace hub
{

struct DockSpot
{
    QPointer<QScreen> screen;                               ///< Null: the dock's own.
    DockCorner corner = DockCorner::BottomRight;
    bool operator==(const DockSpot&) const = default;
};

class DockStage : public QObject
{
    Q_OBJECT

public:
    /** One window. It stays the caller's; one that is destroyed leaves the list by itself. */
    struct Piece
    {
        QWidget* window = nullptr;
        DockSpot spot;
        QSize size;
        QPoint inset;                                       ///< Its distance from the corner's two edges, inside the area that panels leave free.
        bool takesKeys = false;                             ///< It gets the keyboard when the user clicks into it, never before.
        bool operator==(const Piece&) const = default;
    };

    /** What Qt must be told before QApplication exists, or nothing. Only a Wayland desktop that lets no program place its
     *  windows but runs an X server gives a name: "xcb". Asks the desktop itself, takes about a millisecond. */
    static QByteArray platformForDock();
    /** Null, with a reason to show, where this desktop and this start of the program cannot do it. */
    static std::unique_ptr<DockStage> create(ScreenWatch& screens, QString* problem);

    /** Flags and attributes of a dock window, before it is shown for the first time. */
    static void dress(QWidget& window, bool takesKeys);
    /** A property of its windows. True: hidden only because the dock makes way for a film, and back after it. */
    static constexpr char MakesWay[] = "makesWay";

    /** The screen the user has chosen, as in Settings::dockScreen. */
    void setHome(const ScreenId& home);
    QScreen* screen() const { return m_screen; }            ///< The chosen one while it is there, else the primary one. May be null.
    virtual QRect freeArea(const QScreen& screen) const = 0;
    DockSpot spotAt(const QPoint& globalMouse) const;       ///< Where a dragged dock would land.

    /** Exactly these windows are visible from now on, the first one lowest. Costs little when little has changed. */
    void arrange(const QList<Piece>& pieces);
    /** The user has asked for the dock itself (tray, second start, a click on an alert): it gets the keyboard and shows even
     *  above a film, until the keyboard goes to another program. Said before the arrange() that opens it, or a desktop would
     *  put the new windows below the film first. */
    void call();
    /** The keyboard was the dock's own a moment ago, in its own film: it goes on in the page. Nothing is put above anything. */
    void keepKeys();
    /** A dialog of another process is open and must not be covered. For the desktop's file chooser this happens by itself. */
    void standBack(bool on);

    /** Whether a window can follow the mouse while its size is being pulled. Otherwise only an outline does. */
    virtual bool canPullLive() const { return true; }
    /** Whether a window that is shown right after others have gone now and then does not come to the screen. One that must not get
     *  lost has to stay in the list. */
    virtual bool losesNewWindows() const { return false; }

signals:
    void changed();                                         ///< Another screen, size or free area: measure and arrange() again.
    /** Something of the dock opens a dialog, which is not on the screen yet. The dock has to be there first: a window manager
     *  puts a dialog above the window it belongs to only if it can see that one. */
    void dialogOpens();

protected:
    explicit DockStage(ScreenWatch& screens);

    /** Makes the desktop look like pieces(). Never called inside itself, although showing and hiding sends events. */
    virtual void apply() = 0;
    void refresh();                                         ///< Calls apply(). The only way to do that.
    virtual void giveKeys(QWidget& window, quint32 time) = 0; ///< `time` is that of the click, 0 without one.
    virtual void openSheet(QWidget&) {}                     ///< A dialog above one of the windows, in its place but not on the screen yet.
    virtual void screensChanged() {}                        ///< Before changed(): what was measured on the old screens is void.
    virtual void forget(const QWidget*) {}                  ///< A window is destroyed: only its address is left.
    /** Implementations look at more events here and pass all of them on. */
    bool eventFilter(QObject* watched, QEvent* event) override;

    QList<Piece> pieces() const { return m_pieces; }        ///< A copy: it can change while apply() goes through it.
    QRect placeOf(const Piece& piece) const;                ///< In Qt's coordinates.
    QList<QWidget*> openDialogs() const;                    ///< Those above the dock that this program draws, the topmost last.
    bool isCalled() const { return m_called; }
    bool isBack() const { return m_back; }
    QWidget* keysWindow() const;
    void endCall();                                         ///< The user has gone to another program.

private:
    void followScreens();
    bool isAboveDock(const QWidget& dialog) const;

    std::unique_ptr<QObject> m_dialogWatch;                 ///< Finds the dialogs above the dock.
    QList<Piece> m_pieces;
    QList<const QWidget*> m_known;                          ///< Every window that was in a list and still exists.
    QList<QPointer<QWidget>> m_dialogsShown;                ///< And closed ones, until the next one opens.
    ScreenId m_home;
    QPointer<QScreen> m_screen;
    bool m_called = false;
    bool m_keysDue = false;                                 ///< Called for, but its window was not there yet.
    bool m_back = false;
    bool m_applying = false;
    bool m_again = false;                                   ///< refresh() was called meanwhile.
};

} // namespace hub
