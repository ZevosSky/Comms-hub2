/**
 * @file tst_ui_layershell.cpp
 * @brief The dock with its module, Qt's Wayland platform and a small desktop that knows the rules (Desktop.h). Above all:
 *        nothing is left behind on either side.
 *
 * What the stage decides is tested in tst_ui_layerstage. How real desktops behave no test can say.
 */
#include "Desktop.h"
#include "boxes/Sheet.h"
#include "platform/OtherProgram.h"
#include "platform/ScreenWatch.h"
#include "platform/dock/LayerStage.h"
#include "platform/dock/Stages.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QMenu>
#include <QPainter>
#include <QSignalSpy>
#include <QTest>

#include <wayland-client-core.h>

using namespace hub;
using namespace Qt::StringLiterals;
using Role = Desktop::Role;

namespace
{

Desktop* desktop = nullptr;                                 // Of main(): it has to be there before the program.

constexpr uint32_t Top = 1, Bottom = 2, Left = 4, Right = 8; // Anchors, by the numbers of the protocol.

class Page : public QWidget
{
protected:
    void paintEvent(QPaintEvent*) override { QPainter(this).fillRect(rect(), Qt::blue); }
};

struct Dock
{
    Dock()
    {
        stage = createLayerStage(screens, problem);
        if (!stage) { return; }
        DockStage::dress(page, true);
        DockStage::dress(strip, false);
        QObject::connect(stage.get(), &DockStage::changed, &strip, [this] { if (open) { show(); } });
    }
    void show()
    {
        open = true;
        stage->arrange({ { .window = &page, .spot = { {}, corner }, .size = size, .inset = { 56, 18 }, .takesKeys = true },
                         { .window = &strip, .spot = { {}, corner }, .size = { 56, 300 }, .inset = { 0, 18 } } });
    }
    void hide()
    {
        open = false;
        stage->arrange({});
    }
    /** Both windows are on the screen, with a picture, and a click may give the page the keyboard. */
    static bool there(uint32_t keys = 2)
    {
        return QTest::qWaitFor([keys]
        {
            const QList<Desktop::Surface> all = desktop->on(Role::Layer);
            return all.size() == 2 && all[0].picture && all[1].picture && all[0].keys == keys;
        });
    }
    static bool gone() { return QTest::qWaitFor([] { return desktop->on(Role::Layer).isEmpty(); }); }

    bool open = false;
    DockCorner corner = DockCorner::BottomRight;
    QSize size { 400, 300 };
    ScreenWatch screens;
    QString problem;
    Page page;
    Page strip;
    std::unique_ptr<DockStage> stage;                       // First to go, as in the program.
};

/** Until the program has heard everything that the desktop has said. */
void hear()
{
    wl_display_roundtrip(qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>()->display());
    QCoreApplication::processEvents();
}

/** What the program still holds when it is at rest, without the pictures. Of these Qt keeps some for each window, more or fewer
 *  by how fast everything goes. */
QMap<QByteArray, int> held()
{
    QTest::qWait(50);
    hear();
    QMap<QByteArray, int> all = desktop->objects();
    if (all.value("wl_buffer") > 12) { return all; }
    for (const char* one : { "wl_buffer", "wl_shm_pool", "wl_callback" }) { all.remove(one); }
    return all;
}

QScreen* screenNamed(const QString& name)
{
    for (QScreen* screen : QGuiApplication::screens()) { if (screen->name() == name) { return screen; } }
    return nullptr;
}

} // namespace

class TestLayerShell : public QObject
{
    Q_OBJECT

private slots:
    void cleanup()
    {
        desktop->offerPlasma(false);
        desktop->offerLayerShell(4);
        desktop->offerWindows(false);
        desktop->offerLeave(Desktop::Leave::None);
        desktop->film({});
        hear();
        QCOMPARE(desktop->on(Role::Layer).size(), 0);
    }

    void onlyTheRightModuleIsUsed()
    {
        const QString file = QCoreApplication::applicationDirPath() + u"/" COMMSHUB_DOCK_MODULE_DIR "/libdocklayer.so"_s;
        const std::unique_ptr<layer::Shell> shell = loadLayerShell(file);
        QVERIFY(shell && shell->available());
        QVERIFY(!loadLayerShell(file, "6.8.0"));
        QVERIFY(!loadLayerShell(file, ""));
    }

    void desktopsThatCannotSayWhy()
    {
        for (const int version : { 0, 1, 3 })               // Before 4, a window has the keyboard always or never.
        {
            desktop->offerLayerShell(version);
            hear();
            QCOMPARE(Dock().problem, desktopHasNoWay());
        }
        // One that offers it again while a dock is there. The second one is not taken, and so not lost either.
        desktop->offerLayerShell(4);
        hear();
        Dock first;
        QVERIFY(first.stage);
        hear();
        const int objects = desktop->objects().value("zwlr_layer_shell_v1");
        desktop->offerLayerShell(3);
        hear();
        QCOMPARE(desktop->objects().value("zwlr_layer_shell_v1"), objects);
        first.stage.reset();

        // KDE Plasma 5: there, "always" is only a wish.
        desktop->offerPlasma(true);
        hear();
        Dock dock;
        QVERIFY(dock.stage);
        dock.show();
        QVERIFY(Dock::there(0));
        desktop->click({ 5, 5 });
        QTRY_COMPARE(desktop->on(Role::Layer).value(0).keys, 1U);
    }

    void theDesktopHearsThePlace()
    {
        Dock dock;
        QVERIFY(dock.stage);
        dock.show();
        QVERIFY(Dock::there());
        QCOMPARE(dock.stage->freeArea(*dock.stage->screen()).size(), Desktop::OutputSize - QSize(0, Desktop::PanelHeight));
        const Desktop::Surface page = desktop->on(Role::Layer).value(0);
        QCOMPARE(page.name, "comms-hub-dock");
        QCOMPARE(page.output, "left");
        QCOMPARE(page.anchors, Bottom | Right);
        QCOMPARE(page.inset, QMargins(56, 18, 56, 18));
        QCOMPARE(page.size, QSize(400, 300));
        QCOMPARE(page.layer, 2U);
        QCOMPARE(page.zone, 0);
        QCOMPARE(desktop->on(Role::Layer).value(1).keys, 0U);
        QCOMPARE(dock.page.size(), QSize(400, 300));

        // One call for one change, and none without: Sway takes the keyboard away with each of them.
        const auto changes = [] { return desktop->on(Role::Layer).value(0).changes; };
        const int before = changes();
        dock.show();
        hear();
        QCOMPARE(changes(), before);
        dock.size = { 500, 600 };
        dock.show();
        QTRY_COMPARE(dock.page.size(), QSize(500, 600));
        QCOMPARE(desktop->on(Role::Layer).value(0).size, QSize(500, 600));
        QCOMPARE(changes(), before + 1);
        dock.stage->standBack(true);
        QTRY_COMPARE(desktop->on(Role::Layer).value(0).layer, 1U);
        QCOMPARE(changes(), before + 2);
        dock.stage->standBack(false);
        dock.corner = DockCorner::TopLeft;
        dock.show();
        QTRY_COMPARE(desktop->on(Role::Layer).value(0).anchors, Top | Left);
        QVERIFY(Dock::there());
    }

    void aWindowThatQtMakesAnewStaysInTheDock()
    {
        // Qt does that when the first web page comes into a window that is there already.
        Dock dock;
        dock.show();
        QVERIFY(Dock::there());
        dock.page.windowHandle()->destroy();
        dock.page.windowHandle()->show();
        QVERIFY(QTest::qWaitFor([] { return desktop->on(Role::Layer).size() == 2 && desktop->on(Role::Layer).last().picture; }));
        QCOMPARE(desktop->on(Role::Layer).last().anchors, Bottom | Right);
        QCOMPARE(desktop->on(Role::Window).size(), 0);
    }

    void withKWinTheWishComesWithTheClick()
    {
        desktop->offerPlasma(true);
        hear();
        Dock dock;
        dock.show();
        QVERIFY(Dock::there(0));
        QTest::qWait(50);
        QCOMPARE(desktop->on(Role::Layer).value(0).keys, 0U);
        desktop->click({ 5, 5 });
        QTRY_COMPARE(desktop->on(Role::Layer).value(0).keys, 2U);
    }

    /** On Sway, labwc and Wayfire nothing else says that a dock which was called and never clicked is done with. */
    void aCallEndsWithItsFilm()
    {
        desktop->offerWindows(true);
        desktop->film("left");
        hear();
        Dock dock;
        dock.show();
        QVERIFY(Dock::there());
        const auto layers = [] { QList<uint32_t> all; for (const Desktop::Surface& one : desktop->on(Role::Layer)) { all.append(one.layer); } return all; };
        const auto asks = [] { const QMap<QByteArray, int> all = desktop->objects(); return all.value("zwlr_foreign_toplevel_manager_v1") + all.value("zwlr_foreign_toplevel_handle_v1"); };
        QCOMPARE(asks(), 0);                                // Nobody has called.
        QMap<QByteArray, int> before;
        for (int i = 0; i < 12; ++i)
        {
            desktop->film(i % 2 ? "left" : "not told");
            dock.stage->call();
            QTRY_COMPARE(layers(), QList<uint32_t>({ 3, 3 }));
            QCOMPARE(asks(), 3);
            desktop->film({});
            QTRY_COMPARE(layers(), QList<uint32_t>({ 2, 2 }));
            QTRY_COMPARE(asks(), 0);
            if (i == 1) { before = held(); }
        }
        QCOMPARE(held(), before);

        desktop->addOutput("right", { 1920, 0 });
        desktop->film("right");                             // Not in the way.
        hear();
        dock.stage->call();
        hear();
        QTRY_COMPARE(asks(), 0);
        QTRY_COMPARE(layers(), QList<uint32_t>({ 2, 2 }));  // Not at once: a new screen is measured with a surface of its own.
        desktop->film("left");                              // Hours later.
        hear();
        QCOMPARE(layers(), QList<uint32_t>({ 2, 2 }));
        dock.stage->call();
        QTRY_COMPARE(layers(), QList<uint32_t>({ 3, 3 }));
        desktop->removeOutput("right");
        hear();
    }

    void aQuestionComesBackInFrontOfThePage()
    {
        for (const bool likeKWin : { false, true })
        {
            desktop->offerPlasma(likeKWin);
            hear();
            Dock dock;
            dock.show();
            QVERIFY(Dock::there(likeKWin ? 0 : 2));
            Sheet sheet(&dock.page);
            sheet.open();
            QVERIFY(QTest::qWaitFor([] { return desktop->on(Role::Layer).size() == 3 && desktop->on(Role::Layer).last().picture; }));
            const int age = desktop->on(Role::Layer).last().age;
            desktop->click({ 5, 5 });                       // The page. The sheet has all of the program's input.
            QTRY_VERIFY(desktop->on(Role::Layer).size() == 3 && desktop->on(Role::Layer).last().age > age);
            QVERIFY(sheet.isVisible());
            sheet.close();
        }
    }

    /** A program that a press in the dock starts comes to the front only with the desktop's word for it. Qt asks for ordinary windows only. */
    void theDesktopIsAskedForAnotherProgram()
    {
        QStringList answers;
        Dock dock;
        const auto ask = [&](const QObject& context) { askLeave(&context, &dock.page, [&](const QString& leave) { answers.append(leave); }); };
        ask(*this);
        QCOMPARE(answers, QStringList { QString() });       // This one knows nothing of it. Nobody waits.
        answers.clear();

        dock.show();
        QVERIFY(Dock::there());
        desktop->offerLeave(Desktop::Leave::Given);
        hear();
        desktop->click({ 5, 5 }, Role::Layer, 1);
        hear();
        ask(*this);
        QTRY_COMPARE(answers, QStringList { u"leave-1"_s });
        const Desktop::Question question = desktop->questions().value(0);
        QVERIFY(question.serial != 0 && question.seat);
        QCOMPARE(question.serial, desktop->pressed());
        QCOMPARE(question.role, Role::Layer);
        QCOMPARE(question.size, dock.strip.size());

        // From a menu of the strip. It has closed by then, and the desktop would not know who asks.
        {
            QMenu menu(&dock.strip);
            menu.addAction(u"Open WeChat"_s, this, [&] { ask(*this); });
            menu.popup(dock.strip.mapToGlobal(QPoint(5, 5)));
            QVERIFY(QTest::qWaitFor([] { return desktop->on(Role::Popup).value(0).picture; }));
            desktop->click(menu.actionGeometry(menu.actions().constFirst()).center(), Role::Popup);
            QTRY_COMPARE(answers.size(), 2);
            QCOMPARE(desktop->questions().value(1).serial, desktop->pressed());
            QCOMPARE(desktop->questions().value(1).size, dock.size);
        }

        // Plasma up to 6.4 listens only to the window with the keyboard. The strip never has it.
        Page window;
        window.resize(200, 200);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        desktop->activate(true);
        QTRY_COMPARE(qGuiApp->focusWindow(), window.windowHandle());
        desktop->click({ 5, 5 }, Role::Layer, 1);
        hear();
        ask(*this);
        QTRY_COMPARE(answers.size(), 3);
        QCOMPARE(desktop->questions().last().serial, desktop->pressed()); // Ours. Qt has asked for the new window itself.
        QCOMPARE(desktop->questions().last().role, Role::Window);
        desktop->activate(false);
        QTRY_VERIFY(!qGuiApp->focusWindow());
        window.close();

        // Its word for "no" is not one to hand on.
        desktop->offerLeave(Desktop::Leave::Refused);
        hear();
        answers.clear();
        ask(*this);
        QTRY_COMPARE(answers, QStringList { QString() });

        // One that never answers. The program starts all the same, and only once.
        desktop->offerLeave(Desktop::Leave::Silent);
        hear();
        const auto held = [] { const QMap<QByteArray, int> all = desktop->objects(); return QPair(all.value("xdg_activation_v1"), all.value("xdg_activation_token_v1")); };
        const QPair before(held().first, 0);                // Qt has one of the first kind for itself.
        answers.clear();
        QElapsedTimer clock;
        clock.start();
        ask(*this);
        QVERIFY(answers.isEmpty());
        QTRY_COMPARE(answers, QStringList { QString() });
        QVERIFY(clock.elapsed() < 3000);
        QTest::qWait(100);
        QCOMPARE(answers.size(), 1);

        // Whoever has asked is gone before the answer.
        {
            const QObject context;
            ask(context);
        }
        QTest::qWait(700);
        QCOMPARE(answers.size(), 1);
        hear();
        QCOMPARE(held(), before);
    }

    void aHundredOpeningsLeaveNothing()
    {
        Dock dock;
        const auto round = [&]
        {
            dock.show();
            QVERIFY(Dock::there());
            desktop->click({ 5, 5 });                       // Without one a program may not open a menu.
            hear();
            QMenu menu(&dock.page);
            menu.addAction(u"Something"_s);
            menu.popup(dock.page.mapToGlobal(QPoint(5, 5)));
            QTRY_VERIFY(desktop->on(Role::Popup).value(0).overLayer);
            menu.close();
            Sheet sheet(&dock.page);
            sheet.open();
            QTRY_COMPARE(desktop->on(Role::Layer).size(), 3);
            if (dock.corner == DockCorner::TopLeft) { QTRY_VERIFY(desktop->on(Role::Layer).last().picture); } // And without: closed at once.
            sheet.close();
            dock.corner = dock.corner == DockCorner::TopLeft ? DockCorner::BottomRight : DockCorner::TopLeft;
            dock.hide();
            QVERIFY(Dock::gone());
        };
        round();
        round();
        const QMap<QByteArray, int> before = held();
        for (int i = 0; i < 100; ++i)
        {
            round();
            if (QTest::currentTestFailed()) { return; }
        }
        QCOMPARE(held(), before);
    }

    void aScreenThatGoesLeavesNothing()
    {
        Dock dock;
        QSignalSpy screens(&dock.screens, &ScreenWatch::changed);
        QMap<QByteArray, int> before;
        for (int i = 0; i < 12; ++i)
        {
            desktop->addOutput("right", { 1920, 0 }, 2);    // Another scale needs new windows.
            QTRY_VERIFY(screenNamed(u"right"_s));
            dock.stage->setHome(ScreenWatch::idOf(*screenNamed(u"right"_s)));
            dock.show();
            QTRY_COMPARE(desktop->on(Role::Layer).value(0).output, "right");
            QVERIFY(Dock::there());
            Sheet sheet(&dock.page);
            QSignalSpy answered(&sheet, &QDialog::finished);
            sheet.open();
            QTRY_COMPARE(desktop->on(Role::Layer).size(), 3);

            desktop->removeOutput("right");
            QTRY_COMPARE(desktop->on(Role::Layer).value(0).output, "left");
            QTRY_COMPARE(desktop->on(Role::Layer).size(), 3); // The dialog has come along, above both.
            QCOMPARE(desktop->on(Role::Layer).last().size, sheet.size());
            QCOMPARE(desktop->on(Role::Layer).last().output, "left");
            QVERIFY(sheet.isVisible() && answered.isEmpty());
            sheet.close();
            dock.hide();
            QVERIFY(Dock::gone());
            if (i == 1) { before = held(); }
        }
        QCOMPARE(held(), before);
        QCOMPARE(screens.count(), 24);
    }

    void aDialogThatTheDesktopClosesIsANo()
    {
        Dock dock;
        dock.show();
        QVERIFY(Dock::there());
        Sheet sheet(&dock.page);
        QSignalSpy answered(&sheet, &QDialog::finished);
        sheet.open();
        QTRY_COMPARE(desktop->on(Role::Layer).size(), 3);
        desktop->closeTopmost();
        QTRY_COMPARE(answered.count(), 1);
        QCOMPARE(answered.first().first().toInt(), int(QDialog::Rejected));
        QTRY_COMPARE(desktop->on(Role::Layer).size(), 2);
    }

    void aDialogOfTheFullWindowStaysAnOrdinaryOne()
    {
        // The same dialog, once above the dock and once above the full window.
        Dock dock;
        dock.show();
        QVERIFY(Dock::there());
        Page window;
        Sheet sheet(&dock.page);
        sheet.open();
        QTRY_COMPARE(desktop->on(Role::Layer).size(), 3);
        sheet.close();
        window.show();
        QTRY_COMPARE(desktop->on(Role::Window).size(), 1);
        sheet.setParent(&window, sheet.windowFlags());
        sheet.open();
        QTRY_COMPARE(desktop->on(Role::Window).size(), 2);
        QCOMPARE(desktop->on(Role::Layer).size(), 2);
    }

    /** The desktop would give it the keyboard, and with it what the user types into another program. */
    void aQuestionOfAPageWaitsForTheUser()
    {
        const auto windows = [] { return desktop->on(Role::Window).size(); };
        Page window;
        window.resize(500, 400);
        window.show();
        QTRY_COMPARE(windows(), 1);
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        desktop->activate(true);
        QTRY_VERIFY(qGuiApp->focusWindow());
        {
            Sheet question(&window);
            question.setAskedByPage();
            question.open();
            QTRY_COMPARE(windows(), 2);                     // The user is here.
        }
        QTRY_COMPARE(windows(), 1);
        desktop->activate(false);
        QTRY_VERIFY(!qGuiApp->focusWindow());

        Sheet ours(&window);
        ours.open();
        QTRY_COMPARE(windows(), 2);                         // Not a page's.
        ours.close();
        Sheet question(&window);
        question.setAskedByPage();
        QSignalSpy finished(&question, &QDialog::finished);
        question.open();
        QTest::qWait(200);
        QCOMPARE(windows(), 1);
        QVERIFY(question.isOpen());
        desktop->activate(true);
        QTRY_COMPARE(windows(), 2);
        QCOMPARE(finished.count(), 0);
        question.close();
        desktop->activate(false);
        QTRY_VERIFY(!qGuiApp->focusWindow());

        // One that ends while it waits has given its answer, and one that is asked in place of the page as well.
        Sheet waiting(&window);
        waiting.setAskedByPage();
        QTimer::singleShot(100, &waiting, &QDialog::reject);
        QCOMPARE(waiting.exec(), int(QDialog::Rejected));
        QVERIFY(!waiting.isOpen());
        desktop->activate(true);
        QTRY_VERIFY(qGuiApp->focusWindow());
        QTest::qWait(100);
        QCOMPARE(windows(), 1);
    }

    void theEndOfTheDockIsTheEndOfItsWindows()
    {
        const int others = desktop->objects().value("zwlr_layer_shell_v1"); // Before version 3 they stay for good.
        QMap<QByteArray, int> before;
        for (int i = 0; i < 5; ++i)
        {
            {
                Dock dock;
                dock.show();
                QVERIFY(Dock::there());
                dock.stage.reset();
                QVERIFY(Dock::gone());
                hear();
                QCOMPARE(desktop->objects().value("zwlr_layer_shell_v1"), others);
                dock.page.show();                           // An ordinary window from now on.
                QTRY_COMPARE(desktop->on(Role::Window).size(), 1);
            }
            QTRY_COMPARE(desktop->surfaces().size(), 0);
            if (i == 1) { before = held(); }
        }
        QCOMPARE(held(), before);
    }
};

int main(int argc, char** argv)
{
    Desktop here;
    desktop = &here;
    qputenv("QT_QPA_PLATFORM", "wayland");
    qputenv("QT_WAYLAND_DISABLE_WINDOWDECORATION", "1");    // They have surfaces of their own.
    int result = 0;
    {
        QApplication app(argc, argv);
        TestLayerShell test;
        result = QTest::qExec(&test, argc, argv);
    }
    return result;
}
#include "tst_ui_layershell.moc"
