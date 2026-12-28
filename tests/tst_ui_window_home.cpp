/**
 * @file tst_ui_window_home.cpp
 * @brief WindowHome with real widgets: the first place, what is saved and when, screens that go and come back, and the end in
 *        any order. The decisions themselves are in tst_core_home.
 */
#include "Screens.h"

#include "platform/ScreenWatch.h"
#include "ui/window/WindowHome.h"

#include <QSignalSpy>
#include <QTest>
#include <QWidget>
#include <QWindow>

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

} // namespace

class TestWindowHome : public QObject
{
    Q_OBJECT

private slots:
    void init() { screens::set({ Desk }); }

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
    }
};

QTEST_MAIN(TestWindowHome)
#include "tst_ui_window_home.moc"
