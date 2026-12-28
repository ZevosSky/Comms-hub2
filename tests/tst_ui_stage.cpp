/**
 * @file tst_ui_stage.cpp
 * @brief What every way to show the dock has in common: places, screens, the keyboard, dialogs, and windows that vanish.
 */
#include "FakeDockStage.h"
#include "Screens.h"
#include "boxes/Sheet.h"

#include <QSignalSpy>
#include <QTest>
#include <QTimer>

using namespace hub;
using namespace Qt::StringLiterals;

namespace
{

const screens::Screen Left { u"left"_s, { 0, 0, 1920, 1080 } };
const screens::Screen Right { u"right"_s, { 1920, 0, 1280, 720 } };

/** A dock of a page and a strip, before the first arrange(). */
struct Dock
{
    ScreenWatch screens;
    FakeDockStage stage { screens };
    std::unique_ptr<QWidget> page = std::make_unique<QWidget>();
    std::unique_ptr<QWidget> strip = std::make_unique<QWidget>();

    Dock()
    {
        DockStage::dress(*page, true);
        DockStage::dress(*strip, false);
    }
    QList<DockStage::Piece> open(DockCorner corner = DockCorner::BottomLeft) const
    {
        return { { .window = page.get(), .spot = { {}, corner }, .size = { 400, 300 }, .inset = { 56, 18 }, .takesKeys = true },
                 { .window = strip.get(), .spot = { {}, corner }, .size = { 56, 200 }, .inset = { 0, 18 } } };
    }
};

} // namespace

class TestStage : public QObject
{
    Q_OBJECT

private slots:
    void init()
    {
        if (!screens::set({ Left, Right })) { QSKIP("This Qt cannot add screens."); }
    }

    void aDockWindowAsksForNothing()
    {
        QWidget page;
        QWidget strip;
        DockStage::dress(page, true);
        DockStage::dress(strip, false);
        for (const QWidget* window : { &page, &strip })
        {
            QCOMPARE(window->windowType(), Qt::Tool);
            QVERIFY(window->windowFlags() & Qt::FramelessWindowHint);
            QVERIFY(window->testAttribute(Qt::WA_ShowWithoutActivating));
        }
        QVERIFY(strip.windowFlags() & Qt::WindowDoesNotAcceptFocus);
        QVERIFY(!(page.windowFlags() & Qt::WindowDoesNotAcceptFocus));
    }

    void withoutAWayThereIsAReason()
    {
        ScreenWatch screens;
        QString problem;
        QVERIFY(!DockStage::create(screens, &problem));     // The platform of this test has no way.
        QVERIFY(!problem.isEmpty());
        QVERIFY(!DockStage::create(screens, nullptr));
        QVERIFY(DockStage::platformForDock().isEmpty());    // Whoever runs this has chosen the platform.
    }

    void windowsStandInTheirCorner()
    {
        Dock dock;
        dock.stage.panels = { 0, 30, 0, 48 };
        dock.stage.arrange(dock.open());
        QCOMPARE(dock.page->geometry(), QRect(56, 1080 - 48 - 18 - 300, 400, 300));
        QCOMPARE(dock.strip->geometry(), QRect(0, 1080 - 48 - 18 - 200, 56, 200));
        dock.stage.arrange(dock.open(DockCorner::TopRight));
        QCOMPARE(dock.page->geometry(), QRect(1920 - 56 - 400, 30 + 18, 400, 300));
        QCOMPARE(dock.strip->geometry(), QRect(1920 - 56, 30 + 18, 56, 200));

        // Exactly what is in the list is visible.
        dock.stage.arrange({ dock.open().last() });
        QVERIFY(!dock.page->isVisible() && dock.strip->isVisible());
        dock.stage.arrange({});
        QVERIFY(!dock.page->isVisible() && !dock.strip->isVisible());

        // A piece may stand on another screen than the dock: the preview while it is dragged.
        DockStage::Piece preview { .window = dock.strip.get(), .spot = { screens::named(Right.name), DockCorner::TopLeft }, .size = { 56, 200 }, .inset = {} };
        dock.stage.arrange({ preview });
        QTRY_COMPARE(dock.strip->pos(), QPoint(1920, 30));  // Before Qt 6.11 a widget learns a little later where it stands.
    }

    void theDockGoesHomeWhenItsScreenReturns()
    {
        Dock dock;
        QCOMPARE(dock.stage.screen(), screens::named(Left.name)); // The primary one, as long as nothing is chosen.
        QSignalSpy changed(&dock.stage, &DockStage::changed);
        const ScreenId right = ScreenWatch::idOf(*screens::named(Right.name));
        dock.stage.setHome(right);
        QCOMPARE(changed.count(), 1);
        QCOMPARE(dock.stage.screen(), screens::named(Right.name));
        dock.stage.setHome(right);                          // Said again with every change of the settings.
        QCOMPARE(changed.count(), 1);

        screens::set({ Left });
        QCOMPARE(dock.stage.screen(), nullptr);             // Until the change has been heard, and never a screen that is gone.
        dock.stage.arrange(dock.open());
        QTRY_COMPARE(changed.count(), 2);
        QCOMPARE(dock.stage.screen(), screens::named(Left.name));
        screens::set({ Left, Right });
        QTRY_COMPARE(changed.count(), 3);
        QCOMPARE(dock.stage.screen(), screens::named(Right.name));
    }

    void aDraggedDockLandsInTheNearestCorner()
    {
        Dock dock;
        const auto at = [&](int x, int y) { const DockSpot spot = dock.stage.spotAt({ x, y }); return std::pair(spot.screen ? spot.screen->name() : QString(), spot.corner); };
        QCOMPARE(at(100, 100), std::pair(Left.name, DockCorner::TopLeft));
        QCOMPARE(at(1900, 1000), std::pair(Left.name, DockCorner::BottomRight));
        QCOMPARE(at(1921, 700), std::pair(Right.name, DockCorner::BottomLeft));
        QCOMPARE(at(3100, 10), std::pair(Right.name, DockCorner::TopRight));
        QCOMPARE(at(3100, 900), std::pair(Left.name, DockCorner::BottomRight)); // Below the smaller screen: on none, so its own.
    }

    void openingLeavesTheKeyboardAndAClickTakesIt()
    {
        Dock dock;
        QWidget other;
        other.setGeometry(800, 100, 200, 200);
        other.show();
        other.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&other));
        dock.stage.arrange(dock.open());
        QTest::qWait(50);
        QVERIFY(dock.stage.keysGiven.isEmpty());

        QTest::mouseClick(dock.strip->windowHandle(), Qt::LeftButton, {}, QPoint(5, 5));
        QVERIFY(dock.stage.keysGiven.isEmpty());            // The strip never takes it.
        QTest::mouseClick(dock.page->windowHandle(), Qt::LeftButton, {}, QPoint(5, 5));
        QCOMPARE(dock.stage.keysGiven.size(), 1);
        QCOMPARE(dock.stage.keysGiven.first().first, dock.page.get());
        QVERIFY(QTest::qWaitForWindowActive(dock.page.get()));
        QTest::mouseClick(dock.page->windowHandle(), Qt::LeftButton, {}, QPoint(5, 5));
        QCOMPARE(dock.stage.keysGiven.size(), 1);           // It has it.
    }

    void aCalledDockStaysAboveUntilTheUserLeaves()
    {
        Dock dock;
        dock.stage.call();
        QVERIFY(!dock.stage.isCalled());                    // Nothing is there to be called.
        dock.stage.arrange(dock.open());
        dock.stage.call();
        QVERIFY(dock.stage.isCalled());
        QCOMPARE(dock.stage.keysGiven.size(), 1);
        QVERIFY(QTest::qWaitForWindowActive(dock.page.get()));
        QVERIFY(dock.stage.isCalled());
        const int applied = dock.stage.applied;
        emit qGuiApp->focusWindowChanged(nullptr);          // The user has clicked into another program.
        QVERIFY(!dock.stage.isCalled());
        QCOMPARE(dock.stage.applied, applied + 1);          // The desktop was asked again,
        emit qGuiApp->focusWindowChanged(nullptr);
        QCOMPARE(dock.stage.applied, applied + 1);          // once.

        dock.stage.call();
        dock.stage.arrange({});
        QVERIFY(!dock.stage.isCalled());
    }

    void aFoldedDockIsCalledBeforeItOpens()
    {
        Dock dock;
        const QList<DockStage::Piece> folded { dock.open().last() };
        dock.stage.arrange(folded);
        dock.stage.call();
        QVERIFY(dock.stage.isCalled() && dock.stage.keysGiven.isEmpty());
        dock.stage.arrange(dock.open());
        QVERIFY(dock.stage.openedByCall);
        QCOMPARE(dock.stage.keysGiven.size(), 1);
        QCOMPARE(dock.stage.keysGiven.first().first, dock.page.get());
        dock.stage.arrange(dock.open(DockCorner::TopRight));
        QCOMPARE(dock.stage.keysGiven.size(), 1);           // Once.
        dock.stage.arrange(folded);
        QVERIFY(!dock.stage.isCalled());                    // Folded again, it is an ordinary dock.
        dock.stage.arrange(dock.open());
        QVERIFY(!dock.stage.openedByCall);
        QCOMPARE(dock.stage.keysGiven.size(), 1);
    }

    void theKeyboardComesBackWithoutACall()
    {
        Dock dock;
        dock.stage.keepKeys();
        dock.stage.arrange(dock.open());
        QVERIFY(dock.stage.keysGiven.isEmpty());            // There was nothing that could have had it.
        dock.stage.keepKeys();
        QCOMPARE(dock.stage.keysGiven.size(), 1);
        QVERIFY(!dock.stage.isCalled());
    }

    void standingBackIsAskedOnce()
    {
        Dock dock;
        dock.stage.arrange(dock.open());
        const int applied = dock.stage.applied;
        dock.stage.standBack(true);
        dock.stage.standBack(true);
        QVERIFY(dock.stage.isBack());
        QCOMPARE(dock.stage.applied, applied + 1);
        dock.stage.standBack(false);
        QVERIFY(!dock.stage.isBack());
        QCOMPARE(dock.stage.applied, applied + 2);
    }

    void dialogsAreFoundInTheirPlace()
    {
        Dock dock;
        dock.stage.arrange(dock.open());
        Sheet sheet(dock.page.get());
        sheet.resize(200, 100);
        sheet.open();
        QCOMPARE(dock.stage.sheets.size(), 1);
        QCOMPARE(dock.stage.sheets.first().first, &sheet);
        QCOMPARE(dock.stage.sheets.first().second, QRect(QPoint(56 + 100, dock.page->y() + 88), QSize(200, 100))); // Where it stays.
        QCOMPARE(dock.stage.sheets.first().second, sheet.geometry());

        QDialog above(&sheet);                              // One of Qt's own, over the sheet.
        above.open();
        QCOMPARE(dock.stage.sheets.size(), 2);
        QCOMPARE(dock.stage.sheets.last().first, &above);

        // A click into the page below a dialog takes nothing.
        QTest::mouseClick(dock.page->windowHandle(), Qt::LeftButton, {}, QPoint(5, 5));
        QVERIFY(dock.stage.keysGiven.isEmpty());

        above.close();
        sheet.close();
        sheet.open();                                       // The same one again, and only once.
        QCOMPARE(dock.stage.sheets.size(), 3);
        sheet.close();

        QWidget window;                                     // The full window's dialogs are none of the dock's business.
        window.show();
        Sheet elsewhere(&window);
        elsewhere.open();
        QCOMPARE(dock.stage.sheets.size(), 3);
    }

    /** The box of a page belongs to a widget inside the window, and to another window once the page has moved there. */
    void aBoxOfThePageIsFoundAsWell()
    {
        QWidget window;
        Dock dock;
        auto* const around = new QWidget(dock.page.get());
        auto page = std::make_unique<QWidget>(around);
        dock.stage.arrange(dock.open());
        QSignalSpy opens(&dock.stage, &DockStage::dialogOpens);
        Sheet box(page.get());
        box.open();
        QCOMPARE(opens.count(), 1);
        QCOMPARE(dock.stage.sheets.size(), 1);
        QCOMPARE(box.windowHandle()->transientParent(), dock.page->windowHandle());
        Sheet above(&box);
        above.open();
        QCOMPARE(dock.stage.sheets.size(), 2);
        above.close();
        box.close();

        window.show();
        page->setParent(&window);
        box.open();
        QCOMPARE(opens.count(), 2);
        QCOMPARE(dock.stage.sheets.size(), 2);
        box.close();
    }

    void aDialogHoldsWhatIsBelowIt()
    {
        struct Counter : QWidget
        {
            int presses = 0;
            void mousePressEvent(QMouseEvent*) override { ++presses; }
        };
        Dock dock;
        auto counter = std::make_unique<Counter>();
        const Counter& page = *counter;
        DockStage::dress(*counter, true);
        dock.page = std::move(counter);
        dock.stage.arrange(dock.open());
        const auto click = [&] { QTest::mouseClick(page.windowHandle(), Qt::LeftButton, {}, QPoint(5, 5)); return page.presses; };
        QCOMPARE(click(), 1);
        Sheet sheet(dock.page.get());
        sheet.open();
        QCOMPARE(sheet.windowHandle()->transientParent(), page.windowHandle()); // By this the desktop keeps it above the dock.
        QCOMPARE(click(), 1);
        QDialog above(&sheet);
        above.open();
        QCOMPARE(above.windowHandle()->transientParent(), sheet.windowHandle());
        above.close();
        QCOMPARE(click(), 1);
        sheet.close();
        QCOMPARE(click(), 2);
    }

    void theDesktopsFileChooserIsNotCovered()
    {
        // As Qt runs it: a dialog of this program that is never drawn, while another program shows the real one.
        Dock dock;
        QWidget inside(dock.page.get());
        dock.stage.arrange(dock.open());
        {
            QDialog ours(dock.page.get());                  // For one window, the way the picture of an app is chosen.
            ours.setAttribute(Qt::WA_DontShowOnScreen);
            ours.open();
            QVERIFY(dock.stage.isBack());
            QVERIFY(dock.stage.sheets.isEmpty());
            ours.close();
            QVERIFY(!dock.stage.isBack());
        }
        {
            QDialog engines(&inside);                       // For all of them, the way the engine asks for a file to send.
            engines.setAttribute(Qt::WA_DontShowOnScreen);
            bool wasBack = false;
            QTimer::singleShot(0, &engines, [&] { wasBack = dock.stage.isBack(); engines.reject(); });
            engines.exec();
            QVERIFY(wasBack);
            QVERIFY(!dock.stage.isBack());
        }
        Sheet sheet(dock.page.get());                       // One that this program draws itself lies above the dock anyway.
        sheet.open();
        QVERIFY(!dock.stage.isBack());
        sheet.close();
        QVERIFY(!dock.stage.isBack());
    }

    void aDestroyedWindowIsForgotten()
    {
        Dock dock;
        dock.stage.arrange(dock.open());
        const QWidget* const gone = dock.page.get();
        dock.page.reset();
        QCOMPARE(dock.stage.forgotten, QList<const QWidget*> { gone });
        // All of these go through the list.
        dock.stage.standBack(true);
        QCOMPARE(dock.stage.last().size(), 1);
        dock.stage.call();
        QVERIFY(dock.stage.keysGiven.isEmpty());
        screens::set({ Left });
        QSignalSpy changed(&dock.stage, &DockStage::changed);
        QTRY_COMPARE(changed.count(), 1);
    }

    void theLastWordCounts()
    {
        // Showing a window sends events, and whoever hears one may arrange again.
        Dock dock;
        struct Listener : QObject
        {
            std::function<void()> shown;
            bool eventFilter(QObject*, QEvent* event) override
            {
                if (event->type() == QEvent::Show) { shown(); }
                return false;
            }
        } listener;
        int inside = 0;
        listener.shown = [&] { inside = dock.stage.applied; dock.stage.arrange({}); QCOMPARE(dock.stage.applied, inside); };
        dock.page->installEventFilter(&listener);
        dock.stage.arrange(dock.open());
        QCOMPARE(inside, 1);
        QTRY_COMPARE(dock.stage.applied, 2);
        QVERIFY(dock.stage.last().isEmpty());
        QVERIFY(!dock.page->isVisible() && !dock.strip->isVisible());
    }
};

QTEST_MAIN(TestStage)
#include "tst_ui_stage.moc"
