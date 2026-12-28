/**
 * @file tst_ui_x11.cpp
 * @brief The dock on a real X server with a real window manager: other programs' films, and questions of a page.
 *
 * The other program is a second connection to the X server. Without a window manager all of it is skipped; Openbox will do.
 */
#include <QApplication>
#include <QTest>

#ifndef Q_OS_WIN

#include "boxes/Sheet.h"
#include "platform/dock/DockStage.h"
#include "platform/dock/X11Desktop.h"
#include "ui/ThemeHost.h"
#include "ui_driver.h"

#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTimer>

#include <xcb/xcb.h>

#include <algorithm>
#include <cstdlib>
#include <memory>

using namespace hub;
using namespace Qt::StringLiterals;

namespace
{

template <typename T> std::unique_ptr<T, decltype(&std::free)> own(T* reply) { return { reply, &std::free }; }

/** Somebody else at the X server. */
class Stranger
{
public:
    Stranger() : m_x(xcb_connect(nullptr, nullptr)) { m_root = xcb_setup_roots_iterator(xcb_get_setup(m_x)).data->root; }
    ~Stranger() { xcb_disconnect(m_x); }
    Q_DISABLE_COPY_MOVE(Stranger)

    quint32 atom(const char* name) const
    {
        const auto reply = own(xcb_intern_atom_reply(m_x, xcb_intern_atom(m_x, false, quint16(qstrlen(name)), name), nullptr));
        return reply ? reply->atom : 0;
    }
    QList<quint32> read(quint32 window, const char* name) const
    {
        const auto reply = own(xcb_get_property_reply(m_x, xcb_get_property(m_x, false, window, atom(name), XCB_ATOM_ANY, 0, 1000), nullptr));
        if (!reply || reply->format != 32) { return {}; }
        const auto* const first = static_cast<const quint32*>(xcb_get_property_value(reply.get()));
        return { first, first + reply->value_len };
    }
    void write(quint32 window, const char* name, quint32 type, const QList<quint32>& values)
    {
        xcb_change_property(m_x, XCB_PROP_MODE_REPLACE, window, atom(name), type, 32, quint32(values.size()), values.constData());
        xcb_flush(m_x);
    }
    void write(quint32 window, const char* name, const QByteArray& text)
    {
        xcb_change_property(m_x, XCB_PROP_MODE_REPLACE, window, atom(name), atom("UTF8_STRING"), 8, quint32(text.size()), text.constData());
        xcb_flush(m_x);
    }

    quint32 create(const QRect& place)
    {
        const quint32 window = xcb_generate_id(m_x);
        const quint32 white = xcb_setup_roots_iterator(xcb_get_setup(m_x)).data->white_pixel;
        xcb_create_window(m_x, XCB_COPY_FROM_PARENT, window, m_root, qint16(place.x()), qint16(place.y()), quint16(place.width()), quint16(place.height()), 0,
                          XCB_WINDOW_CLASS_INPUT_OUTPUT, XCB_COPY_FROM_PARENT, XCB_CW_BACK_PIXEL, &white);
        // WM_NORMAL_HINTS: the place is the user's.
        write(window, "WM_NORMAL_HINTS", atom("WM_SIZE_HINTS"), QList<quint32> { 3, quint32(place.x()), quint32(place.y()) } + QList<quint32>(15, 0));
        return window;
    }
    void raise(quint32 window)
    {
        const quint32 mode = XCB_STACK_MODE_ABOVE;
        xcb_configure_window(m_x, window, XCB_CONFIG_WINDOW_STACK_MODE, &mode);
        xcb_flush(m_x);
    }
    void show(quint32 window)
    {
        xcb_map_window(m_x, window);
        xcb_flush(m_x);
    }
    void move(quint32 window, const QPoint& corner)
    {
        const quint32 values[] { quint32(corner.x()), quint32(corner.y()) };
        xcb_configure_window(m_x, window, XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y, values);
        xcb_flush(m_x);
    }
    quint32 film()
    {
        const quint32 window = create(QGuiApplication::primaryScreen()->geometry());
        write(window, "_NET_WM_STATE", XCB_ATOM_ATOM, { atom("_NET_WM_STATE_FULLSCREEN") });
        show(window);
        return window;
    }
    void destroy(quint32 window)
    {
        xcb_destroy_window(m_x, window);
        xcb_flush(m_x);
    }

    bool isActive(quint32 window) const { return read(m_root, "_NET_ACTIVE_WINDOW").value(0) == window; }
    quint32 keysAt() const
    {
        const auto reply = own(xcb_get_input_focus_reply(m_x, xcb_get_input_focus(m_x), nullptr));
        return reply ? reply->focus : 0;
    }
    bool isMapped(quint32 window) const
    {
        const auto reply = own(xcb_get_window_attributes_reply(m_x, xcb_get_window_attributes(m_x, window), nullptr));
        return reply && reply->map_state == XCB_MAP_STATE_VIEWABLE;
    }
    /** Whether the first one lies above the second, by the window manager's own list. */
    bool isAbove(quint32 upper, quint32 lower) const
    {
        const QList<quint32> all = read(m_root, "_NET_CLIENT_LIST_STACKING");
        return all.contains(lower) && all.indexOf(upper) > all.indexOf(lower);
    }
    quint32 root() const { return m_root; }

    /** From now on wishes() knows who has asked the window manager for the keyboard. */
    void listen()
    {
        const quint32 mask = XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY | XCB_EVENT_MASK_STRUCTURE_NOTIFY; // Ours, and Qt's.
        xcb_change_window_attributes(m_x, m_root, XCB_CW_EVENT_MASK, &mask);
        xcb_flush(m_x);
    }
    /** By the X server's clock. */
    quint32 now()
    {
        const quint32 window = create({ 0, 0, 1, 1 });
        const quint32 mask = XCB_EVENT_MASK_PROPERTY_CHANGE;
        xcb_change_window_attributes(m_x, window, XCB_CW_EVENT_MASK, &mask);
        write(window, "TEST", XCB_ATOM_CARDINAL, { 1 });
        while (const auto event = own(xcb_wait_for_event(m_x)))
        {
            if ((event->response_type & 0x7F) == XCB_PROPERTY_NOTIFY) { return reinterpret_cast<const xcb_property_notify_event_t*>(event.get())->time; }
        }
        return 0;
    }
    /** The times they gave, for that window. */
    QList<quint32> wishes(quint32 window)
    {
        while (const auto event = own(xcb_poll_for_event(m_x)))
        {
            const auto* const said = reinterpret_cast<const xcb_client_message_event_t*>(event.get());
            if ((event->response_type & 0x7F) != XCB_CLIENT_MESSAGE || said->type != atom("_NET_ACTIVE_WINDOW")) { continue; }
            m_wishes[said->window].append(said->data.data32[1]);
        }
        return m_wishes.value(window);
    }

private:
    QHash<quint32, QList<quint32>> m_wishes;
    xcb_connection_t* m_x;
    quint32 m_root = 0;
};

quint32 idOf(const QWidget& window) { return quint32(window.internalWinId()); }

struct Dock
{
    ScreenWatch screens;
    std::unique_ptr<DockStage> stage = DockStage::create(screens, nullptr);
    QWidget page;
    QWidget strip;

    Dock()
    {
        DockStage::dress(page, true);
        DockStage::dress(strip, false);
    }
    void open()
    {
        stage->arrange({ { .window = &page, .spot = {}, .size = { 700, 500 }, .inset = { 56, 18 }, .takesKeys = true },
                         { .window = &strip, .spot = {}, .size = { 56, 300 }, .inset = { 0, 18 } } });
    }
};

} // namespace

class TestX11 : public QObject
{
    Q_OBJECT

    std::unique_ptr<ThemeHost> m_look;
    bool m_isKde = false;                                   ///< Fonts that the desktop has set came with the application.

private slots:
    void initTestCase()
    {
        if (QGuiApplication::platformName() != u"xcb"_s) { QSKIP("Needs an X server."); }
        const Stranger stranger;
        if (!QTest::qWaitFor([&] { return !stranger.read(stranger.root(), "_NET_SUPPORTING_WM_CHECK").isEmpty(); }, 3000)) { QSKIP("Needs a window manager."); }
        m_isKde = QApplication::font("QMenu").pointSize() == 33 && QApplication::font("QToolButton").pointSize() == 34;
        m_look = std::make_unique<ThemeHost>();
    }

    void aFilmPutsTheDockAway()
    {
        Dock dock;
        dock.open();
        QVERIFY(QTest::qWaitForWindowExposed(&dock.page));
        Stranger other;
        const quint32 film = other.film();
        QTRY_VERIFY(!dock.page.isVisible() && !dock.strip.isVisible());
        other.destroy(film);
        QTRY_VERIFY(dock.page.isVisible() && dock.strip.isVisible());
    }

    /** GNOME now and then misses that a window has got another shape, and then clicks go through the handle. */
    void theHandleKeepsItsShape()
    {
        driver::Dock desk;
        desk.stage.loses = true;
        desk.dock->setActive(true);
        const QWidget* const handle = driver::topLevel(driver::Handle);
        QVERIFY(handle && handle->isVisible());
        const QRegion shape = handle->mask();
        QCOMPARE(shape.boundingRect(), handle->rect());
        desk.dock->collapse();
        QCOMPARE(handle->mask(), shape);
        QTest::qWait(50);                                   // While it comes out of the edge.
        QCOMPARE(handle->mask(), shape);
        driver::click(driver::topLevel(driver::Handle));
        QCOMPARE(handle->mask(), shape);
    }

    /** Subtitles, a clock, the volume: one still sees the film around it. */
    void aSmallWindowAboveAFilmChangesNothing()
    {
        Dock dock;
        dock.open();
        Stranger other;
        const quint32 film = other.film();
        QTRY_VERIFY(!dock.page.isVisible());
        const quint32 small = other.create({ 300, 200, 320, 200 });
        other.show(small);
        QTRY_VERIFY(other.isAbove(small, film));
        QTest::qWait(300);
        QVERIFY(!dock.page.isVisible());
        const quint32 large = other.create({ 100, 60, 1500, 900 }); // What the user works with now.
        other.show(large);
        QTRY_VERIFY(dock.page.isVisible());
    }

    void aPanelThatNeverRestsHidesNoFilm()
    {
        Dock dock;
        dock.open();
        Stranger other;
        const quint32 panel = other.create({ 0, 0, 1920, 24 });
        other.write(panel, "_NET_WM_WINDOW_TYPE", XCB_ATOM_ATOM, { other.atom("_NET_WM_WINDOW_TYPE_DOCK") });
        other.write(panel, "_NET_WM_STRUT", XCB_ATOM_CARDINAL, { 0, 0, 24, 0 });
        other.show(panel);
        QTRY_VERIFY(dock.stage->freeArea(*dock.stage->screen()).top() == 24);
        QTimer busy;
        quint32 height = 24;
        connect(&busy, &QTimer::timeout, this, [&] { other.write(panel, "_NET_WM_STRUT", XCB_ATOM_CARDINAL, { 0, 0, height = 49 - height, 0 }); });
        busy.start(5);
        other.film();
        QTRY_VERIFY_WITH_TIMEOUT(!dock.page.isVisible(), 3000);
    }

    /** KDE has fonts of its own for menus, tooltips and more, and Qt takes them each time an application gets a style. */
    void ourFontIsEverywhere()
    {
        if (!m_isKde) { QSKIP("This Qt has no KDE theme of its own."); }
        const QFont ours = m_look->theme().font(Text::Body);
        QCOMPARE(QApplication::font(), ours);
        QCOMPARE(QApplication::font("QMenu"), ours);
        QCOMPARE(QApplication::font("QToolButton"), ours);
    }

    /** Xfce's window manager keeps a window that moves some pixels away from the edge of the screen, but not one that is shown. */
    void aWindowThatMayNotMoveIsShownAnew_data()
    {
        QTest::addColumn<bool>("always");
        QTest::newRow("only when it moves") << false;
        QTest::newRow("also when it is shown") << true;
    }
    void aWindowThatMayNotMoveIsShownAnew()
    {
        QFETCH(bool, always);
        Dock dock;
        const auto open = [&](int up, int in = 0) { dock.stage->arrange({ { .window = &dock.strip, .spot = {}, .size = { 18, 112 }, .inset = { in, up } } }); };
        open(20);
        QVERIFY(QTest::qWaitForWindowExposed(&dock.strip));
        QTest::qWait(200);
        Stranger other;
        int shown = 0;
        QRect showing = dock.strip.geometry();
        QTimer manager;
        connect(&manager, &QTimer::timeout, this, [&]
        {
            const QRect now = dock.strip.geometry();
            if (!dock.strip.isVisible() || now.right() < 1919 || (now == showing && !(shown && always))) { return; }
            other.move(idOf(dock.strip), now.topLeft() - QPoint(11, 0));
        });
        manager.start(2);
        struct Count : QObject
        {
            int& shown;
            QRect& showing;
            Count(int& number, QRect& at) : shown(number), showing(at) {}
            bool eventFilter(QObject* window, QEvent* event) override
            {
                if (event->type() == QEvent::Show) { ++shown; showing = static_cast<QWidget*>(window)->geometry(); }
                return false;
            }
        } count(shown, showing);
        dock.strip.installEventFilter(&count);
        open(300);
        QTRY_COMPARE(shown, 1);
        QTest::qWait(600);
        QCOMPARE(shown, 1);                                 // No quarrel.
        QCOMPARE(dock.strip.geometry().right() == 1919, !always);
        QVERIFY(dock.strip.isVisible());
        if (always) { return; }

        // Away from there and back, and as when a screen has gone: the window manager alone has moved it.
        showing = {};
        open(300, 40);
        QTRY_COMPARE(dock.strip.geometry().right(), 1879);
        open(300);
        QTRY_COMPARE(shown, 2);
        QTRY_COMPARE(dock.strip.geometry().right(), 1919);
        emit dock.screens.changed();
        showing = {};
        other.move(idOf(dock.strip), dock.strip.geometry().topLeft() - QPoint(11, 0));
        QTRY_COMPARE(shown, 3);
        QTRY_COMPARE(dock.strip.geometry().right(), 1919);
    }

    /** The full window asks for the free area as well. That must not make the dock deaf: both use one connection. */
    void askingForTheFreeAreaDisturbsNobody()
    {
        Dock dock;
        dock.open();
        Stranger other;
        const quint32 panel = other.create({ 0, 0, 1920, 24 });
        other.write(panel, "_NET_WM_WINDOW_TYPE", XCB_ATOM_ATOM, { other.atom("_NET_WM_WINDOW_TYPE_DOCK") });
        other.write(panel, "_NET_WM_STRUT", XCB_ATOM_CARDINAL, { 0, 0, 24, 0 });
        other.show(panel);
        const QScreen& screen = *dock.stage->screen();
        QTRY_COMPARE(dock.stage->freeArea(screen).top(), 24);
        QCOMPARE(X11Desktop::freeAreas().value(&screen), dock.stage->freeArea(screen));
        xcb_connection_t* const ours = qGuiApp->nativeInterface<QNativeInterface::QX11Application>()->connection();
        const auto listens = own(xcb_get_window_attributes_reply(ours, xcb_get_window_attributes(ours, panel), nullptr));
        QVERIFY(listens && (listens->your_event_mask & XCB_EVENT_MASK_PROPERTY_CHANGE));
    }

    /** MATE's window manager does not hear one that is older, and leaves a film above the dock. */
    void aCallIsNotOlderThanTheLastClick()
    {
        Stranger other;
        Dock dock;
        dock.open();
        QVERIFY(QTest::qWaitForWindowExposed(&dock.page));
        QTest::qWait(300);
        QThread::msleep(20);
        const quint32 click = other.now();                  // Qt has no way to hear of it.
        other.listen();
        dock.stage->call();
        QTRY_VERIFY(!other.wishes(idOf(dock.page)).isEmpty());
        QTRY_VERIFY(dock.page.isActiveWindow());
        const QList<quint32> times = other.wishes(idOf(dock.page));
        QVERIFY2(times.last() >= click, qPrintable(u"%1 < %2"_s.arg(times.last()).arg(click)));
        QCOMPARE(times.size(), 2);                          // Ours, then Qt's: that one may come too late for MATE's.
    }

    void aDockThatComesBackGetsTheKeyboard_data()
    {
        QTest::addColumn<int>("filmLasts");
        QTest::newRow("at once") << 100;                    // A page has left its full screen: the dock is on its way.
        QTest::newRow("much later") << 1500;                // Another program's film lay below: the user has gone on long ago.
    }
    void aDockThatComesBackGetsTheKeyboard()
    {
        QFETCH(const int, filmLasts);
        Stranger other;
        const quint32 work = other.create({ 1000, 100, 600, 400 });
        other.show(work);
        QTRY_VERIFY(other.isActive(work));
        Dock dock;
        dock.open();
        QVERIFY(QTest::qWaitForWindowExposed(&dock.page));
        const quint32 film = other.film();
        QTRY_VERIFY(!dock.page.isVisible());
        dock.stage->keepKeys();
        QTest::qWait(filmLasts);
        QVERIFY(!dock.page.isVisible());
        other.destroy(film);
        QTRY_VERIFY(dock.page.isVisible());
        if (filmLasts < 1000) { QTRY_VERIFY(dock.page.isActiveWindow()); }
        QTest::qWait(300);
        QCOMPARE(dock.page.isActiveWindow(), filmLasts < 1000);
    }

    void aPagesQuestionWaitsForAClick()
    {
        Stranger other;
        const quint32 work = other.create({ 100, 100, 600, 400 });
        Dock dock;
        dock.open();
        QVERIFY(QTest::qWaitForWindowExposed(&dock.page));
        other.show(work);
        QTRY_VERIFY(other.isActive(work));
        QTRY_VERIFY(!qGuiApp->focusWindow());
        QTRY_COMPARE(other.keysAt(), work);                 // The window manager says it a moment earlier than it does it.

        Sheet question(&dock.page);
        question.setAskedByPage();
        question.resize(300, 200);
        question.open();
        QVERIFY(QTest::qWaitForWindowExposed(&question));
        QTest::qWait(300);
        QVERIFY(other.isActive(work));
        QCOMPARE(other.keysAt(), work);
        QVERIFY(!question.isActiveWindow());
        QVERIFY(other.isAbove(idOf(question), idOf(dock.page)));

        QTest::mouseClick(question.windowHandle(), Qt::LeftButton, {}, QPoint(10, 10));
        QVERIFY(QTest::qWaitForWindowActive(&question));
        QTRY_COMPARE(other.keysAt(), idOf(question));
        question.close();
        QVERIFY(QTest::qWaitForWindowActive(&dock.page));   // The user is in the dock now.

        // Then the next one may have the keyboard at once.
        Sheet next(&dock.page);
        next.setAskedByPage();
        next.open();
        QVERIFY(QTest::qWaitForWindowActive(&next));
    }

    /** Behind the full window there is no stage to see to it. */
    void norDoesOneOfTheFullWindowTakeTheKeyboard()
    {
        Stranger other;
        const quint32 work = other.create({ 900, 100, 600, 400 });
        QWidget window;
        window.setGeometry(100, 100, 700, 500);
        window.show();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        const auto ask = [&](Sheet& question)
        {
            question.setAskedByPage();
            question.resize(300, 200);
            question.open();
            return QTest::qWaitForWindowExposed(&question);
        };
        {
            Sheet question(&window);
            QVERIFY(ask(question));
            QVERIFY(QTest::qWaitForWindowActive(&question)); // The user is here.
        }
        other.show(work);
        QTRY_VERIFY(other.isActive(work));
        QTRY_VERIFY(!qGuiApp->focusWindow());
        QTRY_COMPARE(other.keysAt(), work);                 // The window manager says it a moment earlier than it does it.
        Sheet question(&window);
        QVERIFY(ask(question));
        QTest::qWait(300);
        QVERIFY(other.isActive(work));
        QCOMPARE(other.keysAt(), work);
        QVERIFY(other.isAbove(idOf(question), idOf(window)));
        // From now on it is like any other window, also for Alt+Tab.
        QTRY_VERIFY(other.read(idOf(question), "WM_HINTS").value(1) == 1);
        window.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&question));
    }

    /** Before the window manager has dealt with it, or with one that never says so: then a click is for us to see to. */
    void aClickIntoItAlwaysCounts()
    {
        Stranger other;
        const quint32 work = other.create({ 900, 100, 600, 400 });
        QWidget window;
        window.setGeometry(100, 100, 700, 500);
        window.show();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        other.show(work);
        QTRY_VERIFY(!qGuiApp->focusWindow() && other.isActive(work));
        Sheet question(&window);
        question.setAskedByPage();
        question.resize(300, 200);
        question.open();
        while (!other.isMapped(idOf(question))) { QThread::msleep(5); } // We have not heard of it yet.
        QTest::mouseClick(question.windowHandle(), Qt::LeftButton, {}, QPoint(10, 10));
        QVERIFY(QTest::qWaitForWindowActive(&question));
        QTRY_COMPARE(other.keysAt(), idOf(question));
    }

    /** For instance a click on "Edit" in the strip, which never has the keyboard. */
    void whatTheUserHasAskedForGetsTheKeyboard()
    {
        Dock dock;
        dock.open();
        QVERIFY(QTest::qWaitForWindowExposed(&dock.page));
        QVERIFY(!qGuiApp->focusWindow());
        Sheet dialog(&dock.page);
        dialog.open();
        QVERIFY(QTest::qWaitForWindowActive(&dialog));
    }

    void aQuestionGoesAndComesWithThePage()
    {
        Stranger other;
        Dock dock;
        dock.open();
        QVERIFY(QTest::qWaitForWindowExposed(&dock.page));
        Sheet question(&dock.page);
        QSignalSpy answered(&question, &QDialog::finished);
        question.resize(300, 200);
        question.open();
        QVERIFY(QTest::qWaitForWindowActive(&question));
        QDialog above(&question);
        above.resize(150, 80);
        above.open();
        QVERIFY(QTest::qWaitForWindowExposed(&above));
        QVERIFY(other.read(idOf(question), "_NET_WM_STATE").contains(other.atom("_NET_WM_STATE_MODAL")));

        for (int round = 0; round < 2; ++round)
        {
            const quint32 film = other.film();
            QTRY_VERIFY(!dock.page.isVisible());
            QTRY_VERIFY(!other.isMapped(idOf(question)) && !other.isMapped(idOf(above)));
            QVERIFY(question.isVisible() && answered.isEmpty()); // Nobody has answered it.
            other.destroy(film);
            QTRY_VERIFY(other.isMapped(idOf(dock.page)) && other.isMapped(idOf(question)) && other.isMapped(idOf(above)));
            QTRY_VERIFY(other.isAbove(idOf(question), idOf(dock.page)) && other.isAbove(idOf(above), idOf(question)));
            QVERIFY(other.isAbove(idOf(question), idOf(dock.strip)));
            QVERIFY(other.read(idOf(question), "_NET_WM_STATE").contains(other.atom("_NET_WM_STATE_MODAL")));
        }
        // Called above a film, it is the question that gets the keyboard.
        other.film();
        QTRY_VERIFY(!other.isMapped(idOf(above)));
        dock.stage->call();
        QTRY_VERIFY(other.isMapped(idOf(above)) && dock.page.isVisible());
        QVERIFY(QTest::qWaitForWindowActive(&above));
        above.close();
        QVERIFY(QTest::qWaitForWindowActive(&question));
        QVERIFY(answered.isEmpty());
    }

    void aQuestionThatComesBackIsInFrontAndTakesNoKeyboard_data()
    {
        QTest::addColumn<bool>("film");
        QTest::newRow("folded") << false;
        QTest::newRow("film") << true;
    }

    /** The question that was open still has to be answered first, but the user types elsewhere. */
    void aQuestionThatComesBackIsInFrontAndTakesNoKeyboard()
    {
        QFETCH(const bool, film);
        Stranger other;
        const quint32 work = other.create({ 20, 20, 300, 200 });
        QWidget handle;
        DockStage::dress(handle, false);
        Dock dock;
        dock.open();
        QVERIFY(QTest::qWaitForWindowExposed(&dock.page));
        other.show(work);
        QTRY_VERIFY(other.isActive(work) && !qGuiApp->focusWindow());
        Sheet question(&dock.page);
        question.setAskedByPage();
        question.resize(300, 200);
        question.open();
        QVERIFY(QTest::qWaitForWindowExposed(&question));
        QTRY_COMPARE(other.keysAt(), work);
        // The strip is beside both. While the user is elsewhere KWin leaves the question below it.
        const auto isInFront = [&] { return other.isAbove(idOf(question), idOf(dock.page)); };
        QTRY_VERIFY(isInFront());

        if (film)
        {
            const quint32 window = other.film();
            QTRY_VERIFY(!other.isMapped(idOf(question)));
            other.destroy(window);
            QTRY_VERIFY(other.isMapped(idOf(question)));
        }
        else
        {
            dock.stage->arrange({ { .window = &handle, .spot = {}, .size = { 18, 112 }, .inset = {} } });
            QTRY_VERIFY(!other.isMapped(idOf(dock.page)));
            dock.open();
        }
        QTRY_VERIFY(other.isMapped(idOf(dock.page)));
        QTRY_VERIFY(isInFront());
        QTest::qWait(300);
        QVERIFY(isInFront());
        QVERIFY(!qGuiApp->focusWindow());
        QCOMPARE(other.keysAt(), work);
    }

    void aQuestionThatIsAnsweredBehindAFilmStaysAway()
    {
        Dock dock;
        dock.open();
        Sheet question(&dock.page);
        question.open();
        QVERIFY(QTest::qWaitForWindowExposed(&question));
        Stranger other;
        const quint32 film = other.film();
        QTRY_VERIFY(!other.isMapped(idOf(question)));
        question.close();                                   // By its page, which has gone somewhere else.
        other.destroy(film);
        QTRY_VERIFY(dock.page.isVisible());
        QTest::qWait(200);
        QVERIFY(!other.isMapped(idOf(question)));
        question.open();
        QTRY_VERIFY(other.isMapped(idOf(question)));
    }

    /** GNOME's window manager is known by its name, puts docks below films and hears no wish for a window it does not know yet. */
    void withGnomeQuestionsAreDocksToo()
    {
        Stranger other;
        const QList<quint32> before = other.read(other.root(), "_NET_SUPPORTING_WM_CHECK");
        const quint32 name = other.create({ 0, 0, 1, 1 });
        other.write(name, "_NET_WM_NAME", "GNOME Shell"_ba);
        other.write(other.root(), "_NET_SUPPORTING_WM_CHECK", XCB_ATOM_WINDOW, { name });
        const auto above = [&](const QWidget& window) { return other.read(idOf(window), "_NET_WM_STATE").contains(other.atom("_NET_WM_STATE_ABOVE")); };
        const quint32 dockType = other.atom("_NET_WM_WINDOW_TYPE_DOCK");
        {
            Dock dock;
            dock.open();
            QVERIFY(QTest::qWaitForWindowExposed(&dock.page));
            QVERIFY(other.read(idOf(dock.page), "_NET_WM_WINDOW_TYPE").contains(dockType) && !above(dock.page));
            Sheet question(&dock.page);
            question.setAskedByPage();
            question.open();
            QVERIFY(QTest::qWaitForWindowExposed(&question));
            QVERIFY(other.read(idOf(question), "_NET_WM_WINDOW_TYPE").contains(dockType) && !above(question));
            // But unlike the page, which stands for itself, it says whose it is: that keeps it above the page.
            QCOMPARE(other.read(idOf(question), "WM_TRANSIENT_FOR"), QList<quint32> { idOf(dock.page) });
            QCOMPARE(other.read(idOf(dock.page), "WM_TRANSIENT_FOR"), QList<quint32>());
            dock.stage->call();
            QTRY_VERIFY(above(dock.page) && above(question));
        }
        {
            // Called while folded. A wish with a time counts as older than the click that called it, and one that comes too early is
            // granted and taken back.
            Dock dock;
            dock.stage->arrange({ { .window = &dock.strip, .spot = {}, .size = { 18, 112 }, .inset = {} } });
            QVERIFY(QTest::qWaitForWindowExposed(&dock.strip));
            other.listen();
            dock.stage->call();
            dock.open();
            QThread::msleep(100);
            QVERIFY(other.wishes(idOf(dock.page)).isEmpty()); // The window manager has not told us of the window yet.
            QTRY_VERIFY(!other.wishes(idOf(dock.page)).isEmpty());
            QTest::qWait(200);
            QCOMPARE(other.wishes(idOf(dock.page)), QList<quint32>({ XCB_CURRENT_TIME }));
        }
        {
            // One that has stayed is the lowest, wherever the window manager puts the new ones.
            Dock dock;
            QWidget handle;
            DockStage::dress(handle, false);
            const DockStage::Piece lowest { .window = &handle, .spot = {}, .size = { 18, 112 }, .inset = { 0, 112 } };
            dock.stage->arrange({ lowest });
            QVERIFY(QTest::qWaitForWindowExposed(&handle));
            dock.stage->arrange({ lowest,
                                  { .window = &dock.page, .spot = {}, .size = { 700, 500 }, .inset = { 56, 18 }, .takesKeys = true },
                                  { .window = &dock.strip, .spot = {}, .size = { 56, 300 }, .inset = { 0, 18 } } });
            QThread::msleep(100);
            other.raise(idOf(handle));
            QThread::msleep(100);
            QVERIFY(other.isAbove(idOf(handle), idOf(dock.strip)));
            QTRY_VERIFY(other.isAbove(idOf(dock.strip), idOf(handle)) && other.isAbove(idOf(dock.page), idOf(handle)));
            QVERIFY(handle.isVisible());
        }
        other.write(other.root(), "_NET_SUPPORTING_WM_CHECK", XCB_ATOM_WINDOW, before);
    }
};

int main(int argc, char** argv)
{
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) { qputenv("QT_QPA_PLATFORM", qEnvironmentVariableIsEmpty("DISPLAY") ? "offscreen" : "xcb"); }
    // As in a KDE session, with a font for menus and another one for tool buttons. See ourFontIsEverywhere().
    const QTemporaryDir settings;
    QFile file(settings.filePath(u"kdeglobals"_s));
    if (!file.open(QIODevice::WriteOnly)) { return 1; }
    file.write("[General]\nmenuFont=Monospace,33,-1,5,50,0,0,0,0,0\ntoolBarFont=Monospace,34,-1,5,50,0,0,0,0,0\n");
    file.close();
    qputenv("XDG_CONFIG_HOME", settings.path().toLocal8Bit());
    qputenv("QT_QPA_PLATFORMTHEME", "kde");
    qputenv("KDE_SESSION_VERSION", "6");
    QApplication app(argc, argv);
    TestX11 test;
    return QTest::qExec(&test, argc, argv);
}

#else

class TestX11 : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase() { QSKIP("Needs an X server."); }
};

QTEST_MAIN(TestX11)

#endif

#include "tst_ui_x11.moc"
