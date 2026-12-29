/**
 * @file tst_ui_screens.cpp
 * @brief ScreenWatch: when it speaks, when it is silent, and how a screen is found again.
 */
#include "Screens.h"
#include "platform/ScreenWatch.h"

#include <QMenu>
#include <QSignalSpy>
#include <QTest>
#include <QWidget>

using namespace hub;
using namespace Qt::StringLiterals;

namespace
{

const screens::Screen Left { u"left"_s, { 0, 0, 1920, 1080 } };
const screens::Screen Right { u"right"_s, { 1920, 0, 1280, 720 } };

#define NEED_SCREENS(...) if (!screens::set(__VA_ARGS__)) { QSKIP("This Qt cannot add screens."); }

} // namespace

class TestScreens : public QObject
{
    Q_OBJECT

private slots:
    void manyChangesAreToldOnce()
    {
        NEED_SCREENS({ Left });
        ScreenWatch watch;
        QSignalSpy changed(&watch, &ScreenWatch::changed);
        QSignalSpy settled(&watch, &ScreenWatch::settled);
        QVERIFY(watch.isSettled());

        // A second monitor is plugged in, and the cable has a loose contact.
        screens::set({ Left, Right });
        screens::set({ Left });
        screens::set({ Left, Right });
        QCOMPARE(changed.count(), 0);
        QVERIFY(!watch.isSettled());
        QTRY_COMPARE(changed.count(), 1);
        QTest::qWait(300);
        QCOMPARE(changed.count(), 1);
        QCOMPARE(settled.count(), 0);

        // What comes before it has settled starts the wait again.
        screens::set({ Left });
        QTRY_COMPARE(changed.count(), 2);
        QTest::qWait(1300);
        QCOMPARE(settled.count(), 0);
        QTRY_COMPARE(settled.count(), 1);
        QVERIFY(watch.isSettled());
        QTest::qWait(1700);
        QCOMPARE(changed.count(), 2);
        QCOMPARE(settled.count(), 1);
    }

    void aMenuDoesNotStayOutsideTheScreen()
    {
        NEED_SCREENS({ Left });
        ScreenWatch watch;
        QMenu menu;
        for (const QString& name : { u"One"_s, u"Two"_s, u"Three"_s }) { menu.addAction(name); }
        menu.popup({ 300, 650 });
        QVERIFY(QTest::qWaitForWindowExposed(&menu));
        screens::set({ { Left.name, { 0, 0, 1600, 900 } } });
        QTest::qWait(50);
        QVERIFY(menu.isVisible());                          // It still fits.
        screens::set({ { Left.name, { 0, 0, 1280, 660 } } });
        QTRY_VERIFY(!menu.isVisible());
    }

    void everyKindOfChangeIsHeard()
    {
        NEED_SCREENS({ Left });
        ScreenWatch watch;
        QSignalSpy changed(&watch, &ScreenWatch::changed);
        screens::set({ Left, Right });
        QTRY_COMPARE(changed.count(), 1);
        screens::set({ Left, { Right.name, { 1920, 200, 1024, 600 } } });
        QTRY_COMPARE(changed.count(), 2);
        // Each of them alone, also of a screen that came later. Qt often says several at once.
        QScreen* const right = screens::named(Right.name);
        emit right->geometryChanged(right->geometry());
        QTRY_COMPARE(changed.count(), 3);
        emit right->availableGeometryChanged(right->availableGeometry());
        QTRY_COMPARE(changed.count(), 4);
        emit right->logicalDotsPerInchChanged(right->logicalDotsPerInch());
        QTRY_COMPARE(changed.count(), 5);
        emit qGuiApp->primaryScreenChanged(right);
        QTRY_COMPARE(changed.count(), 6);
        screens::set({ Left });
        QTRY_COMPARE(changed.count(), 7);
    }

    void aScreenIsAnnouncedBeforeItsWindowsMove()
    {
        NEED_SCREENS({ Left, Right });
        ScreenWatch watch;
        QWidget window;
        window.setGeometry(2000, 50, 200, 100);
        window.show();
        QCOMPARE(window.screen(), screens::named(Right.name));
        bool wasThere = false;
        connect(&watch, &ScreenWatch::leaving, &window, [&](QScreen* screen)
        {
            wasThere = screen->name() == Right.name && window.screen() == screen;
        });
        screens::set({ Left });
        QVERIFY(wasThere);
        QCOMPARE(window.screen(), screens::named(Left.name));
    }

    void aScreenIsFoundAgain()
    {
        NEED_SCREENS({ Left, Right });
        const ScreenId right = ScreenWatch::idOf(*screens::named(Right.name));
        QCOMPARE(right, (ScreenId { Right.name, {} }));     // Three empty answers are not a monitor called "//".
        QCOMPARE(ScreenWatch::find(right), screens::named(Right.name));
        QCOMPARE(ScreenWatch::find({}), nullptr);
        screens::set({ Left });
        QCOMPARE(ScreenWatch::find(right), nullptr);
        screens::set({ Left, Right });
        QCOMPARE(ScreenWatch::find(right), screens::named(Right.name));
    }

    void equalMonitorsAreCounted()
    {
        // As on Windows, which names a screen after its monitor.
        NEED_SCREENS({ { u"Monitor"_s, { 0, 0, 1000, 800 } }, { u"Monitor"_s, { 0, 0, 1000, 800 } } });
        screens::set({ { u"Monitor"_s, { 1000, 0, 1000, 800 } }, { u"Monitor"_s, { 1000, 0, 1000, 800 } } }); // Moves the first only.
        const QList<QScreen*> both = QGuiApplication::screens();
        QCOMPARE(both.size(), 2);
        QTRY_COMPARE(both[0]->geometry().x() + both[1]->geometry().x(), 1000);
        QScreen* const right = both[0]->geometry().x() == 1000 ? both[0] : both[1];
        QScreen* const left = both[0] == right ? both[1] : both[0];
        QCOMPARE(ScreenWatch::idOf(*left).name, u"Monitor"_s);
        QCOMPARE(ScreenWatch::idOf(*right).name, u"Monitor (2)"_s);
        QCOMPARE(ScreenWatch::find(ScreenWatch::idOf(*right)), right);
        QCOMPARE(ScreenWatch::find(ScreenWatch::idOf(*left)), left);
    }

    void theMainScreenComesFirst()
    {
        NEED_SCREENS({ Left });
        screens::set({ Right });                            // Now the primary one,
        screens::set({ { Left.name, Left.area, 144 }, Right }); // and stays it.
        const QList<ScreenArea> areas = ScreenWatch::screens();
        QCOMPARE(areas.size(), 2);
        QCOMPARE(areas[0].area, Right.area);
        QCOMPARE(areas[0].scale, 1.0);
        QCOMPARE(areas[1].area, QRect(0, 0, 1280, 720));
        QCOMPARE(areas[1].workArea, areas[1].area);
        QCOMPARE(areas[1].scale, 1.5);
    }
};

QTEST_MAIN(TestScreens)
#include "tst_ui_screens.moc"
