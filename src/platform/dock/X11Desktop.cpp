/**
 * @file X11Desktop.cpp
 * @brief See X11Desktop.h. Names and meanings are those of the freedesktop "Extended Window Manager Hints" 1.5.
 */
#include "platform/dock/X11Desktop.h"

#include "boxes/X11Keys.h"
#include "core/Geometry.h"

#include <QEvent>
#include <QGuiApplication>
#include <QWindow>
#include <QtMath>

#include <xcb/xcb.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <utility>

namespace hub
{

namespace
{

constexpr quint32 AllDesktops = 0xFFFFFFFF;
constexpr int GatherMs = 30;
constexpr int LongestGatherMs = 300;
constexpr quint32 MaxWords = 4096;                          // Of a property. Any program can write to one.
constexpr qsizetype MaxClients = 1000;                      // The topmost ones; panels are among them.

struct Free { void operator()(void* reply) const { std::free(reply); } };
template <typename T> using Reply = std::unique_ptr<T, Free>;
using Property = Reply<xcb_get_property_reply_t>;

QList<quint32> words(const Property& reply)
{
    if (!reply || reply->format != 32) { return {}; }
    const auto* const first = static_cast<const quint32*>(xcb_get_property_value(reply.get()));
    return QList<quint32>(first, first + reply->value_len);
}

} // namespace

std::unique_ptr<X11Desktop> X11Desktop::create()
{
    xcb_connection_t* const x = x11::connection();
    return x ? std::unique_ptr<X11Desktop>(new X11Desktop(x, true)) : nullptr;
}

QHash<const QScreen*, QRect> X11Desktop::freeAreas()
{
    QHash<const QScreen*, QRect> areas;
    xcb_connection_t* const x = x11::connection();
    if (!x) { return areas; }
    const X11Desktop desktop(x, false);
    for (const QScreen* const screen : QGuiApplication::screens()) { areas.insert(screen, desktop.freeArea(*screen)); }
    return areas;
}

X11Desktop::X11Desktop(xcb_connection_t* connection, bool listens) : m_x(connection), m_listens(listens)
{
    m_root = xcb_setup_roots_iterator(xcb_get_setup(m_x)).data->root;
    static constexpr const char* names[] = {
        "_NET_ACTIVE_WINDOW", "_NET_CLIENT_LIST_STACKING", "_NET_WORKAREA", "_NET_CURRENT_DESKTOP", "_NET_SUPPORTING_WM_CHECK",
        "_NET_WM_STATE", "_NET_WM_DESKTOP", "_NET_WM_WINDOW_TYPE", "_NET_WM_STRUT", "_NET_WM_STRUT_PARTIAL",
        "_NET_WM_STATE_STICKY", "_NET_WM_STATE_ABOVE", "_NET_WM_STATE_SKIP_TASKBAR", "_NET_WM_STATE_SKIP_PAGER",
        "_NET_WM_STATE_FULLSCREEN", "_NET_WM_STATE_HIDDEN", "_NET_WM_STATE_MAXIMIZED_HORZ", "_NET_WM_STATE_MAXIMIZED_VERT",
        "_NET_WM_STATE_DEMANDS_ATTENTION", "_NET_WM_WINDOW_TYPE_DESKTOP", "_NET_WM_WINDOW_TYPE_DOCK", "_NET_WM_WINDOW_TYPE_NORMAL",
        "_NET_WM_USER_TIME", "_COMMS_HUB_NOW" };
    static_assert(std::size(names) == AtomCount);
    xcb_intern_atom_cookie_t asked[AtomCount];
    for (int i = 0; i < AtomCount; ++i) { asked[i] = xcb_intern_atom(m_x, false, quint16(qstrlen(names[i])), names[i]); }
    for (int i = 0; i < AtomCount; ++i)
    {
        const Reply<xcb_intern_atom_reply_t> reply(xcb_intern_atom_reply(m_x, asked[i], nullptr));
        m_atoms[i] = reply ? reply->atom : 0;
    }

    m_soon.setSingleShot(true);
    m_soon.setInterval(GatherMs);
    connect(&m_soon, &QTimer::timeout, this, &X11Desktop::look);
    if (m_listens) { qGuiApp->installNativeEventFilter(this); }
    look();
}

X11Desktop::~X11Desktop()
{
    watch({});
    xcb_flush(m_x);
}

// ---- Own windows

void X11Desktop::adopt(QWidget& window)
{
    prepareEachTime(window);
    // Qt says of a tool window without an owner that it belongs to all windows of the program (ICCCM 4.1.2.6). KWin and Xfce's
    // would minimise the dock with whichever of them the user minimises, and as it is in no taskbar nobody could bring it back.
    // For the desktop it is a window of its own, and of the same type as before: i3 lets that one float.
    QWindow* const handle = window.windowHandle();
    handle->setFlags((handle->flags() & ~Qt::WindowType_Mask) | Qt::Window);
    window.setAttribute(Qt::WA_X11NetWmWindowTypeUtility);
}

void X11Desktop::prepareEachTime(QWidget& window)
{
    m_windows.removeIf([](const QPointer<QWidget>& one) { return one.isNull(); });
    m_windows.append(&window);
    window.installEventFilter(this);
}

void X11Desktop::raise(QWidget& window)
{
    if (const QWindow* const owner = window.windowHandle()->transientParent(); owner && owner->handle())
    {
        // KWin forgets whose dialog it is when the owner is hidden, and leaves it in the layer below the dock. Said again, it listens.
        const quint32 id = quint32(owner->winId());
        xcb_change_property(m_x, XCB_PROP_MODE_REPLACE, quint32(window.winId()), XCB_ATOM_WM_TRANSIENT_FOR, XCB_ATOM_WINDOW, 32, 1, &id);
    }
    window.raise();
    xcb_flush(m_x);                                         // Qt leaves that to the next event.
}

void X11Desktop::proveAgain(QWidget& window)
{
    if (!window.isVisible()) { return; }
    m_unproven.insert(quint32(window.winId()));
    lookSoon();
}

void X11Desktop::adoptDialog(QWidget& dialog)
{
    if (!m_isMutter) { return; }
    // Unlike a window of the dock it has an owner, and the window manager has to know which.
    if (!m_windows.contains(&dialog)) { prepareEachTime(dialog); }
    prepare(quint32(dialog.winId()));
}

void X11Desktop::takeAway(QWidget& dialog)
{
    if (m_away.contains(&dialog)) { return; }
    const quint32 window = quint32(dialog.winId());
    QList<quint32> states = x11::property(m_x, window, m_atoms[WmState]); // The window manager takes them away. One says that it is modal.
    states.removeAll(m_atoms[StateHidden]);
    states.removeAll(m_atoms[StateAttention]);
    m_away.insert(&dialog, states);
    // ICCCM 4.1.4: the second one is for a window manager that has missed the first.
    xcb_unmap_window(m_x, window);
    xcb_unmap_notify_event_t notice {};
    notice.response_type = XCB_UNMAP_NOTIFY;
    notice.event = m_root;
    notice.window = window;
    char padded[32] {};
    std::memcpy(padded, &notice, sizeof notice);
    xcb_send_event(m_x, false, m_root, XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY | XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT, padded);
    xcb_flush(m_x);
}

void X11Desktop::bringBack(QWidget& dialog)
{
    const auto states = m_away.constFind(&dialog);
    if (states == m_away.cend()) { return; }
    const quint32 window = quint32(dialog.winId());
    xcb_change_property(m_x, XCB_PROP_MODE_REPLACE, window, m_atoms[WmState], XCB_ATOM_ATOM, 32, quint32(states->size()), states->constData());
    m_away.erase(states);
    acceptKeys(dialog, false);
    constexpr quint32 never = 0;
    xcb_change_property(m_x, XCB_PROP_MODE_REPLACE, window, m_atoms[UserTime], XCB_ATOM_CARDINAL, 32, 1, &never);
    xcb_map_window(m_x, window);
    xcb_flush(m_x);
}

bool X11Desktop::eventFilter(QObject* watched, QEvent* event)
{
    // Qt sends this before it maps the window, and merges what is there with its own state.
    if (event->type() == QEvent::Show && !event->spontaneous())
    {
        const auto* const window = qobject_cast<QWidget*>(watched);
        if (window && window->windowHandle()) { prepare(quint32(window->winId())); }
    }
    return QObject::eventFilter(watched, event);
}

/** Window managers take all of this away when a window is hidden, so it is written before every showing. */
void X11Desktop::prepare(quint32 window)
{
    const quint32 states[] = { m_atoms[StateSticky], m_atoms[StateSkipTaskbar], m_atoms[StateSkipPager], m_atoms[StateAbove] };
    const quint32 count = m_isMutter && !m_lifted ? 3 : 4;  // Mutter would keep a dock that says "above" over films as well.
    // To Xfce's a tool window belongs to the whole program even if it does not say so.
    if (m_isMutter || m_isXfwm) { xcb_change_property(m_x, XCB_PROP_MODE_REPLACE, window, m_atoms[WindowType], XCB_ATOM_ATOM, 32, 1, &m_atoms[m_isMutter ? TypeDock : TypeNormal]); }
    xcb_change_property(m_x, XCB_PROP_MODE_REPLACE, window, m_atoms[WmDesktop], XCB_ATOM_CARDINAL, 32, 1, &AllDesktops);
    xcb_change_property(m_x, XCB_PROP_MODE_REPLACE, window, m_atoms[WmState], XCB_ATOM_ATOM, 32, count, states);
    m_unproven.insert(window);
}

void X11Desktop::forgetDialog(QWidget& dialog)
{
    m_away.remove(&dialog);
    m_quiet.remove(quint32(dialog.internalWinId()));
    if (m_windows.removeAll(&dialog) > 0) { dialog.removeEventFilter(this); }
}

void X11Desktop::liftAboveFilms(bool on)
{
    if (!m_isMutter || std::exchange(m_lifted, on) == on) { return; }
    for (const QPointer<QWidget>& window : std::as_const(m_windows))
    {
        if (window && window->isVisible()) { ask(quint32(window->winId()), on ? Ask::Above : Ask::NotAbove); }
    }
    xcb_flush(m_x);
}

void X11Desktop::acceptKeys(QWidget& widget, bool accept)
{
    const quint32 window = quint32(widget.winId());
    if (accept) { m_quiet.remove(window); }
    x11::acceptKeys(m_x, window, accept, m_managerName);
}

void X11Desktop::comeQuietly(QWidget& window)
{
    acceptKeys(window, false);
    window.windowHandle()->setProperty("_q_showWithoutActivating", true); // As Qt itself does for the attribute, but too early for a dialog.
    m_quiet.insert(quint32(window.winId()));
}

bool X11Desktop::isNew(const QWidget& window) const
{
    return m_unproven.contains(quint32(window.internalWinId()));
}

void X11Desktop::takeKeys(QWidget& window, quint32 time)
{
    acceptKeys(window, true);
    if (m_isMutter && time == XCB_CURRENT_TIME)
    {
        // Mutter hears no wish that is older than the user's last click, and Qt puts down when it last heard something itself. No time
        // stands for now.
        ask(quint32(window.winId()), Ask::Keys);
        xcb_flush(m_x);
        return;
    }
    if (time == XCB_CURRENT_TIME)
    {
        // Others want to hear a time, and not one before the last click either: MATE's would leave a film above the window that
        // has the keyboard. Only the server knows what time it is, and says so with each notice of a change, if only of nothing.
        m_wantsKeys = &window;
        xcb_change_property(m_x, XCB_PROP_MODE_APPEND, quint32(window.winId()), m_atoms[Now], XCB_ATOM_CARDINAL, 32, 0, nullptr);
        xcb_flush(m_x);
        return;
    }
    takeKeysNow(window, time);
}

void X11Desktop::takeKeysNow(QWidget& window, quint32 time)
{
    acceptKeys(window, true);                               // Again: a window of ours may have lost the keyboard meanwhile.
    window.activateWindow();
    // A window that is passed over takes the keyboard itself when the user clicks into it (ICCCM 4.1.7, "globally active"). Asking the
    // window manager is not enough: Xfce's ignores a program's wish when the focus follows the mouse, i3's when it was asked before.
    // Checked and thrown away: the window may be on its way to the screen, and Qt would print an unexpected error.
    xcb_discard_reply(m_x, xcb_set_input_focus_checked(m_x, XCB_INPUT_FOCUS_PARENT, quint32(window.winId()), time).sequence);
    xcb_flush(m_x);
}

void X11Desktop::ask(quint32 window, Ask what, quint32 time)
{
    const auto send = [&](quint32 type, std::initializer_list<quint32> data)
    {
        xcb_client_message_event_t message {};
        message.response_type = XCB_CLIENT_MESSAGE;
        message.format = 32;
        message.window = window;
        message.type = type;
        std::ranges::copy(data, message.data.data32);
        xcb_send_event(m_x, false, m_root, XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY | XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT,
                       reinterpret_cast<const char*>(&message));
    };
    constexpr quint32 remove = 0;
    constexpr quint32 add = 1;
    switch (what)
    {
    case Ask::Everything:
        send(m_atoms[WmState], { add, m_atoms[StateAbove], m_atoms[StateSticky], 1 });
        send(m_atoms[WmState], { add, m_atoms[StateSkipTaskbar], m_atoms[StateSkipPager], 1 });
        send(m_atoms[WmDesktop], { AllDesktops, 1 });
        break;
    case Ask::Above: send(m_atoms[WmState], { add, m_atoms[StateAbove], 0, 1 }); break;
    case Ask::NotAbove: send(m_atoms[WmState], { remove, m_atoms[StateAbove], 0, 1 }); break;
    case Ask::CalmDown: send(m_atoms[WmState], { remove, m_atoms[StateAttention], 0, 1 }); break;
    case Ask::Keys: send(m_atoms[ActiveWindow], { 1, time, 0 }); break;
    }
}

// ---- What the X server tells

bool X11Desktop::nativeEventFilter(const QByteArray&, void* message, qintptr*)
{
    const auto* const event = static_cast<const xcb_generic_event_t*>(message);
    const quint8 type = event->response_type & 0x7F;
    if (type == XCB_PROPERTY_NOTIFY)
    {
        const auto* const notice = reinterpret_cast<const xcb_property_notify_event_t*>(event);
        const auto is = [&](std::initializer_list<Atom> any)
        {
            return std::ranges::any_of(any, [&](Atom one) { return m_atoms[one] == notice->atom; });
        };
        if (notice->window == m_root)
        {
            // A new manager may get the same number as the last one, so the notice counts and not the value. It has dealt with
            // our windows once it lists them.
            if (is({ WmCheck })) { m_manager = Manager::Arrived; }
            else if (m_manager == Manager::Arrived && is({ ClientsStacking })) { m_manager = Manager::Listing; }
            if (is({ ActiveWindow, ClientsStacking, Workarea, CurrentDesktop, WmCheck })) { lookSoon(); }
        }
        else if (is({ WmState, WmDesktop, Strut, StrutPartial })) { lookSoon(); }
        else if (is({ Now }))
        {
            // Not at once: Qt has yet to see the time.
            const auto take = [this, time = notice->time]
            {
                QWidget* const window = std::exchange(m_wantsKeys, nullptr);
                if (!window || !window->isVisible()) { return; } // Qt would ask when it is shown again, however late that is.
                // Qt holds its wish back until it has seen the window on the screen. When the keyboard comes before any wish, MATE's
                // still counts on the film and leaves it on top.
                ask(quint32(window->winId()), Ask::Keys, time);
                takeKeysNow(*window, XCB_CURRENT_TIME);
            };
            QMetaObject::invokeMethod(this, take, Qt::QueuedConnection);
        }
    }
    else if (type == XCB_CONFIGURE_NOTIFY)
    {
        // A game may fill the screen by its size alone.
        if (m_watched.contains(reinterpret_cast<const xcb_configure_notify_event_t*>(event)->window)) { lookSoon(); }
    }
    else if (type == XCB_CLIENT_MESSAGE)
    {
        // Qt asks the window manager for the keyboard for every modal dialog, sees its own question and takes it for a yes
        // (seen with Qt 6.10 to 6.12). For a dialog that came quietly it is a no.
        const auto* const said = reinterpret_cast<const xcb_client_message_event_t*>(event);
        return said->type == m_atoms[ActiveWindow] && m_quiet.contains(said->window);
    }
    return false;
}

void X11Desktop::lookSoon()
{
    // Each notice starts the wait anew: a window that is dragged sends hundreds. But not for ever, or a panel that never rests
    // would hide a film from us.
    if (!m_soon.isActive()) { m_waiting.start(); }
    else if (m_waiting.hasExpired(LongestGatherMs)) { return; }
    m_soon.start();
}

void X11Desktop::watch(QList<quint32> windows)
{
    if (!m_listens) { return; }
    // Never one of this program's: there is one list of wanted events per window and connection, and Qt keeps its own in it.
    const xcb_setup_t* const setup = xcb_get_setup(m_x);
    windows.removeIf([setup](quint32 id) { return (id & ~setup->resource_id_mask) == setup->resource_id_base; });
    const auto select = [&](quint32 window, quint32 mask)
    {
        // Checked and thrown away: the window may be gone.
        xcb_discard_reply(m_x, xcb_change_window_attributes_checked(m_x, window, XCB_CW_EVENT_MASK, &mask).sequence);
    };
    for (const quint32 window : std::as_const(m_watched)) { if (!windows.contains(window)) { select(window, 0); } }
    for (const quint32 window : std::as_const(windows))
    {
        if (!m_watched.contains(window)) { select(window, XCB_EVENT_MASK_PROPERTY_CHANGE | XCB_EVENT_MASK_STRUCTURE_NOTIFY); }
    }
    m_watched = windows;
}

QRect X11Desktop::nativeRect(const QScreen& screen)
{
    // Qt keeps the corner and scales the size.
    return { screen.geometry().topLeft(), (QSizeF(screen.geometry().size()) * screen.devicePixelRatio()).toSize() };
}

QList<quint32> X11Desktop::ownWindows() const
{
    QList<quint32> own;
    for (const QPointer<QWidget>& window : m_windows) { if (window && window->windowHandle()) { own.append(quint32(window->winId())); } }
    return own;
}

void X11Desktop::look()
{
    m_soon.stop();
    const QList<quint32> own = ownWindows();
    const QList<Client> all = clients();
    const quint32 desktop = x11::property(m_x, m_root, m_atoms[CurrentDesktop]).value(0);
    if (m_manager != Manager::Known) { meetManager(); }

    QList<quint32> listen;
    QList<Client> strangers;
    for (const Client& one : all)
    {
        if (own.contains(one.id)) { continue; }
        strangers.append(one);
        if (!one.strut.isEmpty()) { listen.append(one.id); }
    }
    // The active window may become a full-screen one without anything else changing.
    const quint32 active = x11::property(m_x, m_root, m_atoms[ActiveWindow]).value(0);
    if (active && !own.contains(active) && !listen.contains(active)) { listen.append(active); }
    watch(listen);

    const QList<Panel> panels = panelsOf(strangers);
    const QList<QRect> areas = areasOf(desktop);
    // Mutter puts docks below films itself, and X11 would tell nothing of a film that is a native Wayland window.
    const QList<QRect> covered = m_isMutter ? QList<QRect>() : coveredBy(strangers, desktop);
    const bool moved = panels != m_panels || areas != m_areas || covered != m_covered;
    m_panels = panels;
    m_areas = areas;
    m_covered = covered;

    const bool dealtWith = prove(all);
    const bool isMixedUp = isOutOfOrder(all);
    xcb_flush(m_x);
    if (dealtWith) { emit windowDealtWith(); }
    if (isMixedUp) { emit outOfOrder(); }
    if (moved) { emit changed(); }
}

QList<X11Desktop::Client> X11Desktop::clients() const
{
    // All questions first, then all answers: one trip to the server however many windows there are.
    struct Asked
    {
        quint32 id;
        xcb_get_property_cookie_t state, desktop, type, strutPartial, strut;
        xcb_get_geometry_cookie_t size;
        xcb_translate_coordinates_cookie_t place;
    };
    QList<quint32> ids = x11::property(m_x, m_root, m_atoms[ClientsStacking]);
    if (ids.size() > MaxClients) { ids = ids.last(MaxClients); }
    const xcb_get_geometry_cookie_t rootAsked = xcb_get_geometry(m_x, m_root);
    QList<Asked> asked;
    asked.reserve(ids.size());
    for (const quint32 id : std::as_const(ids))
    {
        const auto get = [&](Atom atom, quint32 length) { return xcb_get_property(m_x, false, id, m_atoms[atom], XCB_ATOM_ANY, 0, length); };
        asked.append({ id, get(WmState, 32), get(WmDesktop, 1), get(WindowType, 8), get(StrutPartial, 12), get(Strut, 4),
                       xcb_get_geometry(m_x, id), xcb_translate_coordinates(m_x, id, m_root, 0, 0) });
    }

    const Reply<xcb_get_geometry_reply_t> root(xcb_get_geometry_reply(m_x, rootAsked, nullptr));
    QList<Client> found;
    found.reserve(ids.size());
    for (const Asked& one : std::as_const(asked))
    {
        Client client;
        client.id = one.id;
        client.states = words(Property(xcb_get_property_reply(m_x, one.state, nullptr)));
        client.desktop = words(Property(xcb_get_property_reply(m_x, one.desktop, nullptr))).value(0, AllDesktops);
        client.types = words(Property(xcb_get_property_reply(m_x, one.type, nullptr)));
        client.strut = words(Property(xcb_get_property_reply(m_x, one.strutPartial, nullptr)));
        const QList<quint32> plain = words(Property(xcb_get_property_reply(m_x, one.strut, nullptr)));
        const Reply<xcb_get_geometry_reply_t> size(xcb_get_geometry_reply(m_x, one.size, nullptr));
        const Reply<xcb_translate_coordinates_reply_t> place(xcb_translate_coordinates_reply(m_x, one.place, nullptr));
        if (!size || !place) { continue; }                  // Gone meanwhile.
        client.place = QRect(place->dst_x, place->dst_y, size->width, size->height);
        if (client.strut.size() < 12) { client.strut.clear(); }
        if (client.strut.isEmpty() && plain.size() >= 4 && root)
        {
            client.strut = plain.first(4) + QList<quint32> { 0, root->height, 0, root->height, 0, root->width, 0, root->width };
        }
        found.append(client);
    }
    return found;
}

void X11Desktop::meetManager()
{
    const QByteArray name = x11::managerName(m_x);          // Cinnamon's says "Mutter (Muffin)" and behaves like the others.
    if (name.isEmpty()) { return; }
    m_managerName = name;
    m_isXfwm = name == "Xfwm4";
    m_isMutter = name.startsWith("GNOME Shell") || (name.startsWith("Mutter") && !name.contains("Muffin"));
}

/** One check after a window was shown or a window manager took over; not more often, or we would fight the user's own choice. */
bool X11Desktop::prove(const QList<Client>& clients)
{
    if (m_manager == Manager::Listing)
    {
        for (const quint32 id : ownWindows()) { m_unproven.insert(id); }
        m_manager = Manager::Known;
    }
    bool found = false;
    for (const Client& one : clients)
    {
        if (!m_unproven.remove(one.id)) { continue; }
        if (one.desktop != AllDesktops || (!m_isMutter && !one.states.contains(m_atoms[StateAbove]))) { ask(one.id, Ask::Everything); }
        // A window shown without the keyboard counts as one that calls for the user. It does not.
        if (one.states.contains(m_atoms[StateAttention])) { ask(one.id, Ask::CalmDown); }
        found = true;
    }
    return found;
}

/** GNOME's window manager puts the page below its own edge when a window that was opened from it closes. */
bool X11Desktop::isOutOfOrder(const QList<Client>& clients)
{
    qsizetype last = -1;
    bool wrong = false;
    for (const Client& one : clients)
    {
        const auto found = std::ranges::find_if(m_windows, [&](const QPointer<QWidget>& window) { return window && window->windowHandle() && window->winId() == one.id; });
        const qsizetype place = found == m_windows.end() ? -1 : m_order.indexOf(found->get());
        if (place < 0) { continue; }
        wrong = wrong || place < last;
        last = place;
    }
    return !std::exchange(m_wasOutOfOrder, wrong) && wrong;
}

QList<X11Desktop::Panel> X11Desktop::panelsOf(const QList<Client>& clients) const
{
    const Reply<xcb_get_geometry_reply_t> root(xcb_get_geometry_reply(m_x, xcb_get_geometry(m_x, m_root), nullptr));
    if (!root) { return {}; }
    const int width = root->width;
    const int height = root->height;
    QList<Panel> panels;
    for (const Client& one : clients)
    {
        if (one.strut.isEmpty()) { continue; }
        // A strut is measured from the edge of the whole desktop, so one of a panel at an inner border runs across other screens.
        // Like KWin, take it for the screen only where the panel stands.
        const auto side = [&](int index) { return int(std::min(one.strut.at(index), 65535u)); };
        const auto add = [&](const QRect& bar, Qt::Edge edge) { panels.append({ bar, edge, one.place.center() }); };
        if (side(0)) { add(QRect(QPoint(0, side(4)), QPoint(side(0) - 1, side(5))), Qt::LeftEdge); }
        if (side(1)) { add(QRect(QPoint(width - side(1), side(6)), QPoint(width - 1, side(7))), Qt::RightEdge); }
        if (side(2)) { add(QRect(QPoint(side(8), 0), QPoint(side(9), side(2) - 1)), Qt::TopEdge); }
        if (side(3)) { add(QRect(QPoint(side(10), height - side(3)), QPoint(side(11), height - 1)), Qt::BottomEdge); }
    }
    return panels;
}

/** Window managers of the GNOME family say it per screen, panels that are no windows of their own included (Cinnamon's). */
QList<QRect> X11Desktop::areasOf(quint32 desktop) const
{
    const QByteArray name = "_GTK_WORKAREAS_D" + QByteArray::number(desktop);
    const Reply<xcb_intern_atom_reply_t> atom(xcb_intern_atom_reply(m_x, xcb_intern_atom(m_x, true, quint16(name.size()), name.constData()), nullptr));
    if (!atom || !atom->atom) { return {}; }
    const QList<quint32> values = x11::property(m_x, m_root, atom->atom);
    QList<QRect> areas;
    for (qsizetype i = 0; i + 3 < values.size(); i += 4) { areas.append(QRect(int(values[i]), int(values[i + 1]), int(values[i + 2]), int(values[i + 3]))); }
    return areas;
}

/** What one sees on each screen: the first window from the top that is neither a panel nor kept above others, nor so small that
 *  one still sees the film around it. */
QList<QRect> X11Desktop::coveredBy(const QList<Client>& clients, quint32 desktop) const
{
    const auto fills = [&](const QRect& area)
    {
        for (auto one = clients.crbegin(); one != clients.crend(); ++one)
        {
            const auto has = [&](Atom state) { return one->states.contains(m_atoms[state]); };
            const quint32 type = one->types.value(0);
            if (has(StateHidden) || (one->desktop != AllDesktops && one->desktop != desktop)) { continue; }
            if (type && (type == m_atoms[TypeDock] || type == m_atoms[TypeDesktop])) { continue; }
            // A game may fill the screen by its size alone; a maximised window without a frame does so, too, and is none.
            const bool full = has(StateFullscreen) || (one->place.contains(area) && !has(StateMaxHorz) && !has(StateMaxVert));
            if (full && one->place.contains(area.center())) { return true; }
            // A question of the page goes with the dock, whatever its size.
            const QWidget* const own = QWidget::find(one->id);
            if (has(StateAbove) || (own && own->windowType() == Qt::Dialog)) { continue; }
            if (geometry::isLargePart((one->place & area).size(), area.size())) { return false; }
        }
        return false;
    };
    QList<QRect> covered;
    for (const QScreen* const screen : QGuiApplication::screens())
    {
        if (const QRect area = nativeRect(*screen); fills(area)) { covered.append(area); }
    }
    return covered;
}

// ---- Answers

QRect X11Desktop::freeArea(const QScreen& screen) const
{
    const QRect whole = nativeRect(screen);
    QRect free = whole;
    const auto told = std::ranges::find_if(m_areas, [&](const QRect& area) { return whole.contains(area.center()); });
    if (told != m_areas.end()) { free = *told & whole; }
    if (!geometry::isLargePart(free.size(), whole.size())) { free = whole; }
    for (const Panel& panel : m_panels)
    {
        if (!whole.contains(panel.home)) { continue; }
        switch (panel.edge)
        {
        case Qt::LeftEdge: free.setLeft(std::max(free.left(), panel.bar.right() + 1)); break;
        case Qt::RightEdge: free.setRight(std::min(free.right(), panel.bar.left() - 1)); break;
        case Qt::TopEdge: free.setTop(std::max(free.top(), panel.bar.bottom() + 1)); break;
        case Qt::BottomEdge: free.setBottom(std::min(free.bottom(), panel.bar.top() - 1)); break;
        }
    }
    if (!geometry::isLargePart(free.size(), whole.size())) { free = whole; } // Any program can say it is a panel.
    const double scale = screen.devicePixelRatio();
    const QPoint offset = free.topLeft() - whole.topLeft();
    return { whole.topLeft() + QPoint(qCeil(offset.x() / scale), qCeil(offset.y() / scale)),
             QSize(int(free.width() / scale), int(free.height() / scale)) };
}

bool X11Desktop::isCovered(const QScreen& screen) const
{
    return m_covered.contains(nativeRect(screen));
}

} // namespace hub
