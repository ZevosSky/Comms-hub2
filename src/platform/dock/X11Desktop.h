/**
 * @file X11Desktop.h
 * @brief What the dock needs from an X11 desktop and Qt does not give: every virtual desktop, a place above other windows, the
 *        free area of each screen, and whether another program's full-screen window covers one.
 *
 * Uses Qt's own connection. The X server tells of every change: no timer runs while nothing happens.
 */
#pragma once

#include "boxes/X11Keys.h"

#include <QAbstractNativeEventFilter>
#include <QByteArray>
#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QRect>
#include <QScreen>
#include <QSet>
#include <QTimer>
#include <QWidget>

#include <memory>

namespace hub
{

class X11Desktop : public QObject, private QAbstractNativeEventFilter
{
    Q_OBJECT

public:
    /** Null when the program does not run on an X server. */
    static std::unique_ptr<X11Desktop> create();
    ~X11Desktop() override;

    /** What no panel covers of each screen of Qt, for any window. Asks once and listens to nothing. Empty without an X server. */
    static QHash<const QScreen*, QRect> freeAreas();

    /** From now on the window is on all virtual desktops, above others and in no task list, each time it is shown. */
    void adopt(QWidget& window);
    /** Looks once more whether a shown window still is what adopt() promised. */
    void proveAgain(QWidget& window);
    /** The windows as they belong on top of each other, the lowest first. See outOfOrder(). */
    void setOrder(const QList<QWidget*>& lowestFirst) { m_order = lowestFirst; }
    void raise(QWidget& window);                            ///< One of the dock's, or a dialog above it.
    /** Of a dialog that is about to be shown: with GNOME it has to be a dock's window as well, or it could lie above a film. */
    void adoptDialog(QWidget& dialog);
    /** Takes a dialog from the screen and brings it back, as it was and without the keyboard. Qt does not notice: a dialog that
     *  is hidden would give its answer. */
    void takeAway(QWidget& dialog);
    void bringBack(QWidget& dialog);
    void forgetDialog(QWidget& dialog);                     ///< It has closed.
    /** GNOME's window manager keeps docks above windows and below films by itself. There this lifts the dock above a film;
     *  elsewhere isCovered() tells when to hide. */
    void liftAboveFilms(bool on);
    QRect freeArea(const QScreen& screen) const;            ///< The part no panel covers, in logical pixels.
    bool isCovered(const QScreen& screen) const;            ///< A full-screen window of another program is what one sees there.

    /** Whether the window may have the keyboard. Window managers hand it on by themselves, for instance when the last other
     *  window of a virtual desktop closes; a window that says no is passed over. */
    void acceptKeys(QWidget& window, bool accept);
    /** Before a window is shown: no window manager gives it the keyboard for being new. */
    void comeQuietly(QWidget& window);
    /** The user wants to type there: a click into it (with the time of that event), or a call for the dock (0). */
    void takeKeys(QWidget& window, quint32 time);
    /** Whether the window manager has yet to deal with a window that was shown. It may not hear a wish before that. */
    bool isNew(const QWidget& window) const;
    bool hearsNewWindows() const { return !m_isMutter; }
    /** GNOME hears of a window from XWayland in two ways. While it is busy, for instance with windows that have just gone, the
     *  picture can overtake the message that says whose it is, and then the window stays invisible for as long as it is open. In
     *  the lab that was the handle of the dock, 1 time in 40 (GNOME 50). */
    bool losesNewWindows() const { return m_isMutter; }

    /** A window that is shown without the keyboard goes below all others that float. */
    bool putsNewWindowsLowest() const { return m_managerName == x11::I3; }

    /** The screens are others now: look again soon. */
    void screensChanged() { lookSoon(); }

signals:
    void changed();                                         ///< A free area or a full-screen window.
    /** The window manager has dealt with a window that was just shown. Some move or widen it: put it in its place again. */
    void windowDealtWith();
    /** The window manager has put a window of the dock below one that it belongs in front of. Said once until they were in order
     *  again: with a window manager that insists nobody would ever stop. */
    void outOfOrder();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    enum Atom { ActiveWindow, ClientsStacking, Workarea, CurrentDesktop, WmCheck, WmState, WmDesktop, WindowType, Strut, StrutPartial,
                StateSticky, StateAbove, StateSkipTaskbar, StateSkipPager, StateFullscreen, StateHidden, StateMaxHorz, StateMaxVert,
                StateAttention, TypeDesktop, TypeDock, TypeNormal, UserTime, Now, AtomCount };
    enum class Manager { Arrived, Listing, Known };         ///< How far a window manager is that has just taken over.
    enum class Ask { Everything, Above, NotAbove, CalmDown, Keys };
    struct Panel
    {
        QRect bar;
        Qt::Edge edge;
        QPoint home;                                        ///< The middle of the panel itself.
        bool operator==(const Panel&) const = default;
    };
    struct Client
    {
        quint32 id = 0;
        QList<quint32> states;
        QList<quint32> types;
        QList<quint32> strut;                               ///< As in _NET_WM_STRUT_PARTIAL, or empty.
        quint32 desktop = 0;
        QRect place;
    };

    X11Desktop(xcb_connection_t* connection, bool listens);
    bool nativeEventFilter(const QByteArray& type, void* message, qintptr* result) override;

    void lookSoon();
    void look();
    QList<quint32> ownWindows() const;
    QList<Client> clients() const;                          ///< Every window the window manager lists, the lowest first.
    void meetManager();
    bool prove(const QList<Client>& clients);               ///< True if a window that was just shown is among them.
    bool isOutOfOrder(const QList<Client>& clients);        ///< True once, see outOfOrder().
    QList<Panel> panelsOf(const QList<Client>& clients) const;
    QList<QRect> areasOf(quint32 desktop) const;
    QList<QRect> coveredBy(const QList<Client>& clients, quint32 desktop) const;

    void prepareEachTime(QWidget& window);                  ///< It is shown.
    void prepare(quint32 window);
    void ask(quint32 window, Ask what, quint32 time = 0);   ///< The time is for the keys. 0: now.
    void takeKeysNow(QWidget& window, quint32 time);
    void watch(QList<quint32> windows);
    static QRect nativeRect(const QScreen& screen);

    xcb_connection_t* m_x;                                  ///< Qt's.
    const bool m_listens;                                   ///< The server keeps one list of wanted events for all of us together.
    quint32 m_root = 0;
    quint32 m_atoms[AtomCount] {};
    QList<QPointer<QWidget>> m_windows;
    QList<QWidget*> m_order;                                ///< Only compared with those in m_windows: one may be gone.
    bool m_wasOutOfOrder = false;
    QSet<quint32> m_unproven;                               ///< Own windows whose state is checked once after they were shown.
    QList<quint32> m_watched;                               ///< Windows of other programs whose properties we hear about.
    Manager m_manager = Manager::Arrived;
    QByteArray m_managerName;
    bool m_isMutter = false;
    bool m_isXfwm = false;
    bool m_lifted = false;
    QList<Panel> m_panels;
    QList<QRect> m_areas;                                   ///< The free area of each screen, where the window manager says so.
    QList<QRect> m_covered;                                 ///< Native rectangles of the screens a full-screen window covers.
    QPointer<QWidget> m_wantsKeys;                          ///< Until the server has said what time it is.
    QSet<quint32> m_quiet;                                  ///< Own windows that came quietly and still wait for their click.
    QHash<const QWidget*, QList<quint32>> m_away;           ///< The states of the dialogs that takeAway() took. Addresses only.
    QTimer m_soon;                                          ///< One look for a burst of notices.
    QElapsedTimer m_waiting;                                ///< Since the first of them.
};

} // namespace hub
