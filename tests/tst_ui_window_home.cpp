/**
 * @file tst_ui_window_home.cpp
 * @brief WindowHome with real widgets: the first place, what is saved and when, screens that go and come back, and the end in
 *        any order. The decisions themselves are in tst_core_home. FilmHome: a full screen that stays one.
 *
 * With "-platform windows" on a Windows desktop it also does what only Windows does; ctest runs it offscreen.
 */
#include "FakeWebView.h"
#include "Screens.h"

#include "core/Geometry.h"
#include "platform/FirstGround.h"
#include "platform/InnerSize.h"
#include "platform/ScreenWatch.h"
#include "ui/Windows.h"
#include "ui/window/FilmHome.h"
#include "ui/window/WindowFrame.h"
#include "ui/window/WindowHome.h"

#include <QPainter>
#include <QSignalSpy>
#include <QTest>
#include <QWidget>
#include <QWindow>

#ifdef Q_OS_WIN
#include <QAbstractNativeEventFilter>
#include <qt_windows.h>
#endif

#include <memory>

using namespace hub;

namespace
{

constexpr int RestedMs = 600;                               // Longer than a window's rest.
const screens::Screen Desk { QStringLiteral("desk"), { 0, 0, 1920, 1080 } };
const screens::Screen Side { QStringLiteral("side"), { 1920, 0, 1920, 1080 } };

struct Window
{
    explicit Window(const std::optional<WindowPlacement>& place, Qt::WindowFlags flags = Qt::FramelessWindowHint) : widget(nullptr, flags)
    {
        widget.setMinimumSize(200, 100);
        home = new WindowHome(widget, watch, place, flags & Qt::FramelessWindowHint ? 0 : geometry::TitleBar);
    }
    QRect here() const { return widget.windowHandle()->geometry(); }

    ScreenWatch watch;
    QWidget widget;
    WindowHome* home;
};

#ifdef Q_OS_WIN
/** Every frame of the system is thicker than Qt believes, as after a change of the scale. */
class ThickFrames : public QAbstractNativeEventFilter
{
public:
    int more = 3;

    ThickFrames() { qApp->installNativeEventFilter(this); }

private:
    bool nativeEventFilter(const QByteArray&, void* message, qintptr* result) override
    {
        const auto* const msg = static_cast<const MSG*>(message);
        if (msg->message != WM_NCCALCSIZE || !(GetWindowLongPtrW(msg->hwnd, GWL_STYLE) & WS_THICKFRAME)) { return false; }
        *result = DefWindowProcW(msg->hwnd, msg->message, msg->wParam, msg->lParam);
        RECT& inside = *reinterpret_cast<RECT*>(msg->lParam); // In both forms of the message.
        inside = { inside.left + more, inside.top, inside.right - more, inside.bottom - more };
        return true;
    }
};

/** A window that can draw its own title bar, as the main one. */
class Framed : public QWidget
{
public:
    WindowFrame* const frame = new WindowFrame(this, { [](QPoint) { return WindowFrame::Hit::Content; }, [](bool, bool) {}, [] {} });

private:
    void resizeEvent(QResizeEvent* event) override { QWidget::resizeEvent(event); frame->place(); }
    void changeEvent(QEvent* event) override { QWidget::changeEvent(event); if (event->type() == QEvent::WindowStateChange) { frame->place(); } }
    bool nativeEvent(const QByteArray& type, void* message, qintptr* result) override { return frame->nativeEvent(message, result) || QWidget::nativeEvent(type, message, result); }
};

/** One that has not drawn itself yet when it appears. */
class Grounded : public QWidget
{
public:
    FirstGround* const ground = new FirstGround(this, [] { return QColor(200, 150, 100); });

private:
    bool nativeEvent(const QByteArray& type, void* message, qintptr* result) override { return ground->nativeEvent(message, result) || QWidget::nativeEvent(type, message, result); }
    void paintEvent(QPaintEvent*) override { QPainter(this).fillRect(rect(), QColor(10, 20, 30)); }
};

/** What Windows has of the window at a point of its inside. No other window can be before it. */
QColor insideOf(HWND window, QPoint at)
{
    const HDC from = GetDC(window);
    const COLORREF colour = GetPixel(from, at.x(), at.y());
    ReleaseDC(window, from);
    return { GetRValue(colour), GetGValue(colour), GetBValue(colour) };
}

/** What is on the screen above the inside of the window, left of the buttons and right of the title. */
QColor titleBarOf(HWND window)
{
    RECT outside {};
    GetWindowRect(window, &outside);
    POINT inside {};
    ClientToScreen(window, &inside);
    const HDC screen = GetDC(nullptr);
    const COLORREF colour = GetPixel(screen, (outside.left + outside.right) / 2, inside.y - (inside.y - outside.top) / 3);
    ReleaseDC(nullptr, screen);
    return { GetRValue(colour), GetGValue(colour), GetBValue(colour) };
}

/** With everything that Windows counts as the window. */
QRect frameOf(HWND window)
{
    RECT all {};
    GetWindowRect(window, &all);
    return { QPoint(all.left, all.top), QPoint(all.right - 1, all.bottom - 1) };
}

/** What a program hears when the screens change. */
void announce(HWND window, QSignalSpy& changed)
{
    SendMessageW(window, WM_DISPLAYCHANGE, 32, MAKELPARAM(800, 600));
    QVERIFY(changed.wait(1000));
}

/** A page that is seen. */
class Page : public test::FakeWebView
{
public:
    using FakeWebView::FakeWebView;
    QWidget* widget() override { return m_widget.get(); }

private:
    std::unique_ptr<QWidget> m_widget = std::make_unique<QWidget>();
};
#endif

} // namespace

class TestWindowHome : public QObject
{
    Q_OBJECT

private slots:
    void init() { if (screens::set({ Desk })) { QTRY_COMPARE(QGuiApplication::primaryScreen()->geometry(), Desk.area); } }

    void aSavedPlaceOutOfSight()
    {
        const WindowPlacement saved { { 5000, 100, 400, 300 }, false };
        Window window(saved);
        QSignalSpy moved(window.home, &WindowHome::moved);
        QCOMPARE(window.widget.size(), QSize(400, 300)); // Before it is shown: it does not jump.
        QVERIFY(QGuiApplication::primaryScreen()->availableGeometry().contains(window.widget.geometry()));
        window.widget.show();
        QTest::qWait(RestedMs);
        QCOMPARE(*window.home->place(), saved);             // It goes back when that screen does.
        QCOMPARE(moved.count(), 0);
        window.widget.move(20, 30);
        QTRY_COMPARE(moved.count(), 1);
        QCOMPARE(window.home->place()->bounds, QRect(20, 30, 400, 300));
    }

    void isSavedOnceAfterTheLastChange()
    {
        Window window(WindowPlacement { { 10, 10, 300, 200 }, false });
        QSignalSpy moved(window.home, &WindowHome::moved);
        window.widget.show();
        QTest::qWait(RestedMs);
        for (int i = 0; i < 50; ++i) { window.widget.setGeometry(i, i, 300 + i, 200); QTest::qWait(5); }
        QTRY_COMPARE(moved.count(), 1);
        QCOMPARE(*window.home->place(), (WindowPlacement { { 49, 49, 349, 200 }, false }));
        window.widget.showMaximized();
        QTRY_COMPARE(moved.count(), 2);
        QCOMPARE(*window.home->place(), (WindowPlacement { { 49, 49, 349, 200 }, true }));
        // Neither of these is a place that anybody wants back at the next start.
        window.widget.showMinimized();
        window.widget.showFullScreen();
        QTest::qWait(RestedMs);
        QCOMPARE(window.home->place()->bounds, QRect(49, 49, 349, 200));
    }

    void whatWasJustDoneCanBeTakenAtOnce()
    {
        Window window(WindowPlacement { { 10, 10, 300, 200 }, false });
        QSignalSpy moved(window.home, &WindowHome::moved);
        window.widget.show();
        QTest::qWait(RestedMs);
        window.widget.move(70, 80);
        window.home->takeNow();                             // The program ends.
        QCOMPARE(moved.count(), 1);
        QCOMPARE(window.home->place()->bounds, QRect(70, 80, 300, 200));
        window.home->takeNow();
        QTest::qWait(RestedMs);
        QCOMPARE(moved.count(), 1);
    }

    void aMaximisedStartKeepsTheNormalSize()
    {
        const WindowPlacement saved { { 300, 200, 500, 400 }, true };
        Window window(saved);
        QSignalSpy moved(window.home, &WindowHome::moved);
        window.widget.show();                               // As the window is shown everywhere else.
        QVERIFY(window.widget.isMaximized());
        QTest::qWait(RestedMs);
        QCOMPARE(*window.home->place(), saved);
        QCOMPARE(moved.count(), 0);
        window.widget.showNormal();
        QTRY_COMPARE(moved.count(), 1);
        QCOMPARE(window.here(), saved.bounds);
    }

    /** Xfce gives the size first and says afterwards that it is the maximised one. */
    void maximisedByTheDesktopInTwoSteps()
    {
        if (!screens::set({ Desk })) { QSKIP("needs a desktop that says so"); }
        Window window(WindowPlacement { { 300, 200, 500, 400 }, false });
        window.widget.show();
        QTest::qWait(RestedMs);
        window.widget.setGeometry(0, 0, 1920, 1050);
        screens::maximisedByTheDesktop(*window.widget.windowHandle());
        QTRY_VERIFY(window.home->place()->maximized);
        QCOMPARE(window.home->place()->bounds, QRect(300, 200, 500, 400));
    }

    void aHiddenStartForgetsNothing()
    {
        const WindowPlacement saved { { 300, 200, 500, 400 }, true };
        Window window(saved);
        window.home->takeNow();
        QTest::qWait(RestedMs);
        QCOMPARE(*window.home->place(), saved);
        window.widget.showMinimized();                      // Without a tray it waits in the taskbar.
        QTest::qWait(RestedMs);
        QCOMPARE(*window.home->place(), saved);
        window.widget.setWindowState(window.widget.windowState() & ~Qt::WindowMinimized);
        QVERIFY(window.widget.isMaximized());
    }

    void goesHomeWithItsScreen()
    {
        if (!screens::set({ Desk, Side })) { QSKIP("needs screens that come and go"); }
        const WindowPlacement saved { { 2200, 100, 800, 600 }, false };
        Window window(saved);
        QSignalSpy moved(window.home, &WindowHome::moved);
        QSignalSpy settled(&window.watch, &ScreenWatch::settled);
        window.widget.show();
        QTest::qWait(RestedMs);
        QCOMPARE(window.here(), saved.bounds);
        screens::set({ Desk });
        QVERIFY(settled.wait(3000));
        QVERIFY(QRect(0, 0, 1920, 1080).contains(window.here()));
        QCOMPARE(window.here().size(), saved.bounds.size());
        QTest::qWait(RestedMs);
        screens::set({ Desk, Side });
        QVERIFY(settled.wait(3000));
        QCOMPARE(window.here(), saved.bounds);
        QTest::qWait(RestedMs);
        QCOMPARE(moved.count(), 0);                         // Nobody has moved it but the screens and we.
    }

    /** A dialog says nowhere where it belongs, and may be up while the screens change. */
    void aWindowWithoutAPlaceTakesItsFirst()
    {
        if (!screens::set({ Desk, Side })) { QSKIP("needs screens that come and go"); }
        Window window(std::nullopt);
        QSignalSpy settled(&window.watch, &ScreenWatch::settled);
        window.widget.setGeometry(2500, 300, 400, 300);
        window.widget.show();
        QTRY_VERIFY(window.home->place());
        QCOMPARE(window.home->place()->bounds, QRect(2500, 300, 400, 300));
        screens::set({ Desk });
        QVERIFY(settled.wait(3000));
        QVERIFY(QRect(0, 0, 1920, 1080).contains(window.here()));
        screens::set({ Desk, Side });
        QVERIFY(settled.wait(3000));
        QCOMPARE(window.here(), QRect(2500, 300, 400, 300));
    }

    void hiddenWhileTheScreensChange()
    {
        if (!screens::set({ Desk, Side })) { QSKIP("needs screens that come and go"); }
        Window window(WindowPlacement { { 2200, 100, 800, 600 }, false });
        QSignalSpy settled(&window.watch, &ScreenWatch::settled);
        window.widget.show();
        QTest::qWait(RestedMs);
        window.widget.hide();
        screens::set({ Desk });
        QVERIFY(settled.wait(3000));
        window.widget.show();
        QTRY_VERIFY(QRect(0, 0, 1920, 1080).contains(window.here()));
        QCOMPARE(window.home->place()->bounds, QRect(2200, 100, 800, 600));
    }

    /** The user can change who draws the title bar while the window is open. */
    void aTitleBarThatComesLater()
    {
        if (!screens::set({ Desk })) { QSKIP("needs screens that change"); }
        Window window(WindowPlacement { { 100, 0, 400, 300 }, false });
        QSignalSpy settled(&window.watch, &ScreenWatch::settled);
        window.widget.show();
        QTest::qWait(RestedMs);
        QCOMPARE(window.here(), QRect(100, 0, 400, 300));
        window.widget.overrideWindowFlags(window.widget.windowFlags().setFlag(Qt::FramelessWindowHint, false));
        screens::set({ { Desk.name, { 0, 0, 1600, 900 } } });
        QVERIFY(settled.wait(3000));
        QCOMPARE(window.here(), QRect(100, geometry::TitleBar, 400, 300));
    }

    void aRefusedMoveDoesNotHideTheNextOne()
    {
        /** A window manager that leaves the window where it is and says nothing. */
        struct Stubborn : QObject
        {
            explicit Stubborn(QWidget& window) : widget(window), place(window.geometry()) { widget.installEventFilter(this); }
            bool eventFilter(QObject*, QEvent* event) override
            {
                if (event->type() != QEvent::Move && event->type() != QEvent::Resize) { return false; }
                if (widget.windowHandle()->geometry() != place) { widget.windowHandle()->setGeometry(place); }
                return true;
            }
            QWidget& widget;
            QRect place;
        };

        if (!screens::set({ Desk })) { QSKIP("needs screens that change"); }
        Window window(WindowPlacement { { 100, 500, 400, 300 }, false });
        QSignalSpy moved(window.home, &WindowHome::moved);
        QSignalSpy settled(&window.watch, &ScreenWatch::settled);
        window.widget.show();
        QTest::qWait(RestedMs);
        {
            const Stubborn manager(window.widget);
            screens::set({ { Desk.name, { 0, 0, 1280, 720 } } });
            QVERIFY(settled.wait(3000));
            QTest::qWait(RestedMs);
            QCOMPARE(window.here(), manager.place);
        }
        QCOMPARE(moved.count(), 0);
        window.widget.move(50, 60);
        QTRY_COMPARE(moved.count(), 1);
        QCOMPARE(window.home->place()->bounds, QRect(50, 60, 400, 300));
    }

    /** One mode after the other, and a system that moves the window in proportion each time. */
    void theOldScreenBringsTheOldPlace()
    {
        if (!screens::set({ Desk })) { QSKIP("needs screens that change"); }
        const WindowPlacement saved { { 60, 40, 900, 620 }, false };
        // The program starts with the user, and the screen gets its real size a moment later.
        screens::set({ { Desk.name, { 0, 0, 1024, 768 } } });
        QTRY_COMPARE(QGuiApplication::primaryScreen()->geometry().size(), QSize(1024, 768));
        Window window(saved);
        QSignalSpy moved(window.home, &WindowHome::moved);
        QSignalSpy settled(&window.watch, &ScreenWatch::settled);
        window.widget.show();
        QTest::qWait(100);
        const auto change = [&](const QSize& size, const QPoint& movedBySystem)
        {
            screens::set({ { Desk.name, { QPoint(0, 0), size } } });
            window.widget.windowHandle()->setPosition(movedBySystem);
            QVERIFY(settled.wait(3000));
        };
        change({ 1920, 1080 }, { 112, 56 });
        QTRY_COMPARE(window.here(), saved.bounds);
        change({ 1024, 768 }, { 39, 27 });
        change({ 1366, 768 }, { 52, 27 });
        QCOMPARE(window.here(), QRect(52, 27, 900, 620));
        change({ 1920, 1080 }, { 72, 37 });
        QTRY_COMPARE(window.here(), saved.bounds);
        // There and back before anything comes to rest.
        screens::set({ { Desk.name, { 0, 0, 1024, 768 } } });
        QCoreApplication::processEvents();
        QCoreApplication::processEvents();
        change({ 1920, 1080 }, { 61, 39 });
        QTRY_COMPARE(window.here(), saved.bounds);
        QTest::qWait(RestedMs);
        QCOMPARE(moved.count(), 0);
    }

    void pulledOffAfterItWasMaximised_data()
    {
        QTest::addColumn<QList<QSize>>("modes");
        QTest::addColumn<QRect>("to");
        QTest::addColumn<bool>("isUsers");
        const QList<QSize> none, game { { 1280, 720 }, Desk.area.size() }, smaller { { 1366, 768 } };
        QTest::newRow("after a maximised start") << none << QRect(700, 300, 900, 650) << true;
        QTest::newRow("after a game") << game << QRect(700, 300, 800, 600) << true;
        QTest::newRow("snapped on another screen") << smaller << QRect(0, 0, 683, 768) << true;
        QTest::newRow("a window manager that counts its title bar") << smaller << QRect(100, 131, 800, 600) << false;
    }
    /** Nobody can move it for as long as it is maximised. What comes first afterwards is the user's all the same. */
    void pulledOffAfterItWasMaximised()
    {
        QFETCH(const QList<QSize>, modes);
        QFETCH(const QRect, to);
        QFETCH(const bool, isUsers);
        if (!screens::set({ Desk })) { QSKIP("needs screens that change"); }
        const WindowPlacement saved { { 100, 100, 800, 600 }, true };
        Window window(saved);
        QSignalSpy settled(&window.watch, &ScreenWatch::settled);
        window.widget.show();
        QTest::qWait(RestedMs);
        for (const QSize& mode : modes)
        {
            screens::set({ { Desk.name, { QPoint(0, 0), mode } } });
            QVERIFY(settled.wait(3000));
        }
        QCOMPARE(*window.home->place(), saved);
        window.widget.showNormal();
        window.widget.windowHandle()->setGeometry(to);
        QTest::qWait(2 * RestedMs);
        QCOMPARE(window.here(), to);
        QCOMPARE(*window.home->place(), (WindowPlacement { isUsers ? to : saved.bounds, false }));
    }

    /** Windows first shrinks the window of a film like any other, and Qt then says that it is an ordinary one. */
    void aFilmFillsItsScreenWhateverItIs()
    {
        if (!screens::set({ Desk })) { QSKIP("needs screens that change"); }
        ScreenWatch watch;
        QSignalSpy settled(&watch, &ScreenWatch::settled);
        QWidget film(nullptr, Qt::FramelessWindowHint);
        film.setGeometry(Desk.area);
        film.showFullScreen();
        screens::ordinary(*film.windowHandle(), { 0, 0, 1919, 1080 }); // Qt's own rounding at some scales.
        new FilmHome(film, watch);
        const auto here = [&film] { return film.windowHandle()->geometry(); };
        QTRY_COMPARE_WITH_TIMEOUT(here(), Desk.area, 300);
        for (const QSize& mode : { QSize(640, 480), QSize(1920, 1080), QSize(1280, 1024) })
        {
            screens::ordinary(*film.windowHandle(), { 0, 0, 640, 432 });
            screens::set({ { Desk.name, { QPoint(0, 0), mode } } });
            QTRY_COMPARE_WITH_TIMEOUT(here(), QRect(QPoint(0, 0), mode), 300); // At once.
            screens::ordinary(*film.windowHandle(), { 0, 0, 640, 432 }); // And once more, while the screens come to rest.
            QVERIFY(settled.wait(3000));
            QTest::qWait(RestedMs);
            QCOMPARE(here(), QRect(QPoint(0, 0), mode));
        }
    }

    void aFilmGoesBackToItsScreen()
    {
        if (!screens::set({ Desk, Side })) { QSKIP("needs screens that come and go"); }
        ScreenWatch watch;
        QSignalSpy settled(&watch, &ScreenWatch::settled);
        QWidget film(nullptr, Qt::FramelessWindowHint);
        film.setGeometry(Side.area);
        film.showFullScreen();
        new FilmHome(film, watch);
        const auto here = [&film] { return film.windowHandle()->geometry(); };
        QTest::qWait(RestedMs);
        QCOMPARE(here(), Side.area);
        screens::ordinary(*film.windowHandle(), Side.area); // While it is in full screen, Qt's own part for these tests moves it.
        screens::set({ Desk });                             // The monitor sleeps.
        QTRY_COMPARE_WITH_TIMEOUT(here(), Desk.area, 300);
        QVERIFY(settled.wait(3000));
        QTest::qWait(RestedMs);
        screens::set({ Desk, Side });
        QTRY_COMPARE_WITH_TIMEOUT(here(), Side.area, 300);
        QVERIFY(settled.wait(3000));
        // The user sends it to the other one, and that is its screen from now on.
        film.windowHandle()->setGeometry(QRect(100, 100, 1920, 1080));
        QTRY_COMPARE(here(), Desk.area);
        screens::set({ { Desk.name, { 0, 0, 1280, 720 } }, { Side.name, { 1280, 0, 1920, 1080 } } });
        QTRY_COMPARE_WITH_TIMEOUT(here(), QRect(0, 0, 1280, 720), 300);
        QVERIFY(settled.wait(3000));
    }

    void aMinimisedFilmIsLeftAlone()
    {
        if (!screens::set({ Desk })) { QSKIP("needs screens that change"); }
        ScreenWatch watch;
        QSignalSpy settled(&watch, &ScreenWatch::settled);
        QWidget film(nullptr, Qt::FramelessWindowHint);
        film.setGeometry(Desk.area);
        film.showFullScreen();
        new FilmHome(film, watch);
        QTest::qWait(RestedMs);
        screens::ordinary(*film.windowHandle(), Desk.area);
        film.setWindowState(Qt::WindowMinimized);
        QVERIFY(film.isMinimized());
        screens::set({ { Desk.name, { 0, 0, 1280, 720 } } });
        QVERIFY(settled.wait(3000));
        QVERIFY(film.isMinimized());
        film.setWindowState(Qt::WindowNoState);
        QTRY_COMPARE(film.windowHandle()->geometry(), QRect(0, 0, 1280, 720));
    }

    /** What Windows does on its own, without a change of the screen: that is not for a test to do on somebody's computer. */
    void aFrameThatQtDoesNotKnow()
    {
#ifndef Q_OS_WIN
        QSKIP("Qt knows the frames of this system");
#else
        if (QGuiApplication::platformName() != QLatin1String("windows")) { QSKIP("needs the desktop"); }
        ThickFrames frames;
        test::FakeWebViews views;
        auto view = std::make_unique<Page>(views, Service {});
        QWidget* const page = view->widget();
        ScreenWatch watch;
        const QPointer<PopupWindow> popup = new PopupWindow(std::move(view), QStringLiteral("App"), {}, QRect(100, 100, 500, 400));
        const auto* const home = new WindowHome(*popup, watch, WindowPlacement { popup->geometry(), false });
        const auto pixels = [&popup](const QSize& units) { return (QSizeF(units) * popup->devicePixelRatioF()).toSize(); };
        const auto fits = [&]
        {
            const QSize rest = inner::pixels(*popup) - pixels(page->size());
            return rest.width() >= 0 && rest.height() >= 0 && rest.width() <= 2 && rest.height() <= 2;
        };
        popup->show();
        QTRY_COMPARE_WITH_TIMEOUT(inner::pixels(*popup), pixels({ 500, 400 }), 300); // As was asked for, and before it is learned.
        QTRY_COMPARE(page->size(), QSize(500, 400));
        QTest::qWait(RestedMs);
        QVERIFY(home->place());
        QCOMPARE(home->place()->bounds.size(), QSize(500, 400));
        frames.more = 9;
        SetWindowPos(reinterpret_cast<HWND>(popup->winId()), nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        QVERIFY(inner::pixels(*popup).width() < pixels({ 500, 400 }).width());
        QTRY_VERIFY(page->width() < 500 && fits());             // It would be cut off otherwise.
        inner::setSize(*popup, { 500, 400 });
        QCOMPARE(inner::pixels(*popup), pixels({ 500, 400 }));
        QTRY_COMPARE(page->size(), QSize(500, 400));
        delete popup;
#endif
    }

    /** With the messages that Windows sends while the mouse button is down on a title bar. */
    void aWindowInTheUsersHand()
    {
#ifndef Q_OS_WIN
        QSKIP("no other system says so");
#else
        if (QGuiApplication::platformName() != QLatin1String("windows")) { QSKIP("needs the desktop"); }
        constexpr UINT Only = SWP_NOZORDER | SWP_NOACTIVATE;
        const WindowPlacement saved { { 100, 100, 500, 400 }, false };
        Window window(saved);
        QSignalSpy changed(&window.watch, &ScreenWatch::changed), settled(&window.watch, &ScreenWatch::settled);
        window.widget.show();
        QTest::qWait(RestedMs);
        const HWND handle = reinterpret_cast<HWND>(window.widget.winId());
        // The screens come to rest while the user is at it, and have the last word only afterwards.
        SendMessageW(handle, WM_ENTERSIZEMOVE, 0, 0);
        SetWindowPos(handle, nullptr, -3000, 100, 0, 0, Only | SWP_NOSIZE);
        announce(handle, changed);
        QVERIFY(settled.wait(3000));
        QCOMPARE(frameOf(handle).x(), -3000);
        SetWindowPos(handle, nullptr, 300, 200, 0, 0, Only | SWP_NOSIZE);
        SendMessageW(handle, WM_EXITSIZEMOVE, 0, 0);
        QTRY_COMPARE(window.home->place()->bounds, window.here());
        QCOMPARE(frameOf(handle).x(), 300);
        // Dropped before they come to rest.
        announce(handle, changed);
        SendMessageW(handle, WM_ENTERSIZEMOVE, 0, 0);
        SetWindowPos(handle, nullptr, 250, 150, 0, 0, Only | SWP_NOSIZE);
        SendMessageW(handle, WM_EXITSIZEMOVE, 0, 0);
        QVERIFY(settled.wait(3000));
        QCOMPARE(frameOf(handle).x(), 250);
        QCOMPARE(window.home->place()->bounds, window.here());
        // A click on the title bar is no move.
        announce(handle, changed);
        SetWindowPos(handle, nullptr, 260, 155, 0, 0, Only | SWP_NOSIZE);
        SendMessageW(handle, WM_ENTERSIZEMOVE, 0, 0);
        SendMessageW(handle, WM_EXITSIZEMOVE, 0, 0);
        const QRect before = window.home->place()->bounds;
        QVERIFY(settled.wait(3000));
        QTest::qWait(RestedMs);
        QCOMPARE(window.home->place()->bounds, before);
#endif
    }

    void whatWindowsDoesBelowAMaximisedWindow()
    {
#ifndef Q_OS_WIN
        QSKIP("no other system does that");
#else
        if (QGuiApplication::platformName() != QLatin1String("windows")) { QSKIP("needs the desktop"); }
        const WindowPlacement saved { { 100, 100, 500, 400 }, true };
        Window window(saved);
        QSignalSpy changed(&window.watch, &ScreenWatch::changed), settled(&window.watch, &ScreenWatch::settled);
        window.widget.show();
        QTest::qWait(RestedMs);
        const HWND handle = reinterpret_cast<HWND>(window.widget.winId());
        QVERIFY(IsZoomed(handle));
        // The screens change, and with them the place that the window goes back to.
        WINDOWPLACEMENT below {};
        below.length = sizeof below;
        QVERIFY(GetWindowPlacement(handle, &below));
        OffsetRect(&below.rcNormalPosition, 90, 60);
        QVERIFY(SetWindowPlacement(handle, &below));
        announce(handle, changed);
        QVERIFY(settled.wait(3000));
        ShowWindow(handle, SW_RESTORE);
        QTest::qWait(2 * RestedMs);
        QCOMPARE(*window.home->place(), (WindowPlacement { saved.bounds, false }));
        // Pulled off the upper edge by the user, it stays where it is dropped.
        ShowWindow(handle, SW_MAXIMIZE);
        announce(handle, changed);
        QVERIFY(settled.wait(3000));
        SendMessageW(handle, WM_ENTERSIZEMOVE, 0, 0);
        ShowWindow(handle, SW_RESTORE);
        SetWindowPos(handle, nullptr, 250, 150, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        SendMessageW(handle, WM_EXITSIZEMOVE, 0, 0);
        QTest::qWait(2 * RestedMs);
        QCOMPARE(frameOf(handle).x(), 250);
        QCOMPARE(window.home->place()->bounds, window.here());
#endif
    }

    void anotherTitleBarWhileMaximised_data()
    {
        QTest::addColumn<bool>("own");
        QTest::newRow("our own") << true;
        QTest::newRow("the system's") << false;
    }
    void anotherTitleBarWhileMaximised()
    {
#ifndef Q_OS_WIN
        QSKIP("the window manager keeps it maximised");
#else
        if (QGuiApplication::platformName() != QLatin1String("windows")) { QSKIP("needs the desktop"); }
        QFETCH(const bool, own);
        Framed window;
        window.frame->setOwn(!own);
        window.setGeometry(100, 100, 500, 400);
        window.show();
        const HWND handle = reinterpret_cast<HWND>(window.winId());
        QTest::qWait(RestedMs);
        const QRect normal = frameOf(handle);
        ShowWindow(handle, SW_MAXIMIZE);
        QTRY_VERIFY(window.isMaximized());
        window.frame->setOwn(own);
        QTest::qWait(RestedMs);
        QVERIFY(IsZoomed(handle) && window.isMaximized());
        QCOMPARE(window.contentsMargins().isNull(), !own);  // What is over the edges is ours to keep free only if there is no frame there.
        const QRect large = frameOf(handle);
        ShowWindow(handle, SW_RESTORE);
        QTRY_VERIFY(!window.isMaximized());
        QCOMPARE(frameOf(handle), normal);
        QVERIFY(window.contentsMargins().isNull());
        ShowWindow(handle, SW_MAXIMIZE);
        QTRY_VERIFY(window.isMaximized());
        QCOMPARE(frameOf(handle), large);                   // It was as large as with this title bar from the start.
#endif
    }

    /** Until the event loop comes to its first picture, which at a start takes a while. */
    void aWindowIsNeverBlack()
    {
#ifndef Q_OS_WIN
        QSKIP("no other system shows a window before its picture");
#else
        if (QGuiApplication::platformName() != QLatin1String("windows")) { QSKIP("needs the desktop"); }
        Grounded window;
        window.setGeometry(100, 100, 500, 400);
        window.show();
        const HWND handle = reinterpret_cast<HWND>(window.winId());
        const QPoint middle(250, 200);
        QCOMPARE(insideOf(handle, middle), QColor(200, 150, 100)); // No event has been handled yet.
        QTRY_COMPARE(insideOf(handle, middle), QColor(10, 20, 30));
        // And never again: it would flicker below what is drawn.
        RedrawWindow(handle, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ERASENOW);
        QCOMPARE(insideOf(handle, middle), QColor(10, 20, 30));
#endif
    }

    void theSystemsTitleBarHasOurColour_data()
    {
        QTest::addColumn<bool>("dark");
        QTest::newRow("dark") << true;
        QTest::newRow("light") << false;
    }
    /** The user can switch to it while the window is there. */
    void theSystemsTitleBarHasOurColour()
    {
#ifndef Q_OS_WIN
        QSKIP("the window manager has its own colours");
#else
        if (QGuiApplication::platformName() != QLatin1String("windows")) { QSKIP("needs the desktop"); }
        QFETCH(const bool, dark);
        Framed window;
        window.setWindowFlag(Qt::WindowStaysOnTopHint);
        QPalette palette;
        palette.setColor(QPalette::Window, dark ? Qt::black : Qt::white);
        palette.setColor(QPalette::WindowText, dark ? Qt::white : Qt::black);
        window.setPalette(palette);
        window.frame->setOwn(true);
        window.setGeometry(100, 100, 500, 400);
        window.show();
        QTest::qWait(RestedMs);
        window.frame->setOwn(false);
        QTest::qWait(RestedMs);
        const QColor bar = titleBarOf(reinterpret_cast<HWND>(window.winId()));
        QVERIFY2(dark ? bar.lightness() < 90 : bar.lightness() > 165, qPrintable(bar.name()));
#endif
    }

    void nobodyMakesAFilmSmaller()
    {
#ifndef Q_OS_WIN
        QSKIP("no other system does that");
#else
        if (QGuiApplication::platformName() != QLatin1String("windows")) { QSKIP("needs the desktop"); }
        ScreenWatch watch;
        QWidget film(nullptr, Qt::FramelessWindowHint);
        film.setGeometry(QGuiApplication::primaryScreen()->geometry());
        film.showFullScreen();
        new FilmHome(film, watch);
        const HWND window = reinterpret_cast<HWND>(film.winId());
        MONITORINFO monitor {};
        monitor.cbSize = sizeof monitor;
        QVERIFY(GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor));
        const auto fills = [&]
        {
            RECT here {};
            GetWindowRect(window, &here);
            return EqualRect(&here, &monitor.rcMonitor) != FALSE;
        };
        QTRY_VERIFY(fills());
        SetWindowPos(window, nullptr, 0, 0, 640, 432, SWP_NOZORDER | SWP_NOACTIVATE);
        QVERIFY(fills());
        SetWindowPos(window, nullptr, 30, 40, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        QVERIFY(fills());
        ShowWindow(window, SW_MINIMIZE);
        QTRY_VERIFY(film.isMinimized());
        emit watch.changed();
        QVERIFY(IsIconic(window));
        ShowWindow(window, SW_RESTORE);
        QTRY_VERIFY(!IsIconic(window) && fills());
        QTest::qWait(RestedMs);
        QVERIFY(fills());
#endif
    }

    void eitherMayGoFirst()
    {
        auto watch = std::make_unique<ScreenWatch>();
        auto window = std::make_unique<QWidget>();
        new WindowHome(*window, *watch);
        window->show();
        window.reset();                                     // Its timers and connections go with it.
        window = std::make_unique<QWidget>();
        new WindowHome(*window, *watch, WindowPlacement { { 10, 10, 300, 200 }, false });
        window->show();
        watch.reset();
        QTest::qWait(RestedMs);                             // Its rest is over, and nobody knows the screens any more.
        window->move(50, 60);
        QTest::qWait(RestedMs);
        QCOMPARE(window->pos(), QPoint(50, 60));
        auto again = std::make_unique<ScreenWatch>();
        new FilmHome(*window, *again);
        again.reset();
        window->move(20, 30);
        QTest::qWait(RestedMs);                             // It has nobody to ask any more, and that is all.
    }
};

QTEST_MAIN(TestWindowHome)
#include "tst_ui_window_home.moc"
