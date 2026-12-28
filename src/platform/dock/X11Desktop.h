/**
 * @file X11Desktop.h
 * @brief What the dock needs from an X11 desktop and Qt does not give: every virtual desktop, a place above other windows, the
 *        free area of each screen, and whether another program's full-screen window covers one.
 *
 * Uses Qt's own connection. The X server tells of every change: no timer runs while nothing happens.
 */
#pragma once

#include <QAbstractNativeEventFilter>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QRect>
#include <QScreen>
#include <QSet>
#include <QTimer>
#include <QWidget>

#include <memory>

struct xcb_connection_t;

namespace hub
{

class X11Desktop : public QObject, private QAbstractNativeEventFilter
{
    Q_OBJECT

public:
    /** Null when the program does not run on an X server. */
    static std::unique_ptr<X11Desktop> create();
    ~X11Desktop() override;

    /** From now on the window is on all virtual desktops, above others and in no task list, each time it is shown. */
    void adopt(QWidget& window);
    /** Looks once more whether a shown window still is what adopt() promised. */
    void proveAgain(QWidget& window);
    /** The windows as they belong on top of each other, the lowest first. See outOfOrder(). */
    void setOrder(const QList<QWidget*>& lowestFirst) { m_order = lowestFirst; }
    void raise(QWidget& window);                            ///< One of the dock's, or a dialog above it.
    /** GNOME's window manager keeps docks above windows and below films by itself. There this lifts the dock above a film;
     *  elsewhere isCovered() tells when to hide. */
    void liftAboveFilms(bool on);
    QRect freeArea(const QScreen& screen) const;            ///< The part no panel covers, in logical pixels.
    bool isCovered(const QScreen& screen) const;            ///< A full-screen window of another program is what one sees there.

    /** Whether the window may have the keyboard. Window managers hand it on by themselves, for instance when the last other
     *  window of a virtual desktop closes; a window that says no is passed over. */
    void acceptKeys(QWidget& window, bool accept);
    /** The user wants to type there: a click into it (with the time of that event), or a call for the dock (0). */
    void takeKeys(QWidget& window, quint32 time);

    /** A window that is shown without the keyboard goes below all others that float. */
    bool putsNewWindowsLowest() const { return m_isI3; }

    /** The screens are others now: look again soon. */
    void screensChanged() { m_soon.start(); }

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
    enum Atom { ActiveWindow, ClientsStacking, Workarea, CurrentDesktop, WmCheck, WmName, WmState, WmDesktop, WindowType, Strut, StrutPartial,
                StateSticky, StateAbove, StateSkipTaskbar, StateSkipPager, StateFullscreen, StateHidden, StateMaxHorz, StateMaxVert,
                StateAttention, TypeDesktop, TypeDock, TypeNormal, Protocols, TakeFocus, AtomCount };
    enum class Manager { Arrived, Listing, Known };         ///< How far a window manager is that has just taken over.
    enum class Ask { Everything, Above, NotAbove, CalmDown };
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

    explicit X11Desktop(xcb_connection_t* connection);
    bool nativeEventFilter(const QByteArray& type, void* message, qintptr* result) override;

    void look();
    QList<quint32> ownWindows() const;
    QList<Client> clients() const;                          ///< Every window the window manager lists, the lowest first.
    void meetManager();
    bool prove(const QList<Client>& clients);               ///< True if a window that was just shown is among them.
    bool isOutOfOrder(const QList<Client>& clients);        ///< True once, see outOfOrder().
    QList<Panel> panelsOf(const QList<Client>& clients) const;
    QList<QRect> areasOf(quint32 desktop) const;
    QList<QRect> coveredBy(const QList<Client>& clients, quint32 desktop) const;

    void prepare(quint32 window);
    void ask(quint32 window, Ask what);
    void watch(QList<quint32> windows);
    QList<quint32> property(quint32 window, quint32 atom) const;
    static QRect nativeRect(const QScreen& screen);

    xcb_connection_t* m_x;                                  ///< Qt's.
    quint32 m_root = 0;
    quint32 m_atoms[AtomCount] {};
    QList<QPointer<QWidget>> m_windows;
    QList<QWidget*> m_order;                                ///< Only compared with those in m_windows: one may be gone.
    bool m_wasOutOfOrder = false;
    QSet<quint32> m_unproven;                               ///< Own windows whose state is checked once after they were shown.
    QList<quint32> m_watched;                               ///< Windows of other programs whose properties we hear about.
    Manager m_manager = Manager::Arrived;
    bool m_isI3 = false;
    bool m_isMutter = false;
    bool m_isXfwm = false;
    bool m_lifted = false;
    QList<Panel> m_panels;
    QList<QRect> m_areas;                                   ///< The free area of each screen, where the window manager says so.
    QList<QRect> m_covered;                                 ///< Native rectangles of the screens a full-screen window covers.
    QTimer m_soon;                                          ///< One look for a burst of notices.
};

} // namespace hub
