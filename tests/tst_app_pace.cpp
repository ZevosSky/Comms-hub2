/**
 * @file tst_app_pace.cpp
 * @brief The keeper of the pace with pages that only remember what they were told. The clock is ours, so nothing waits.
 */
#include "FakeWebView.h"
#include "Screens.h"
#include "app/PaceKeeper.h"

#include <QDialog>
#include <QElapsedTimer>
#include <QHBoxLayout>
#include <QRandomGenerator>
#include <QTest>
#include <QWidget>

using namespace hub;
using namespace Qt::StringLiterals;

namespace
{

class Page : public test::FakeWebView
{
public:
    using FakeWebView::FakeWebView;
    ~Page() override { delete m_body.data(); }              // Its window may have gone first and taken it along.

    QWidget* widget() override { return m_body; }

private:
    QPointer<QWidget> m_body = new QWidget;
};

Service app(const QString& id)
{
    Service service;
    service.id = id;
    return service;
}

/** Goes to the desktop of this window, or to another one, where nothing of it can be seen. False: there is no other one here. */
bool canBeSeen(QWidget& window, bool can)
{
    return screens::goToDesktop(can ? 0 : 1) && QTest::qWaitFor([&] { return window.windowHandle()->isExposed() == can; }, 2000);
}

constexpr const char* OneDesktop = "needs X11 and a window manager with several desktops";

struct Window : QWidget { using QWidget::destroy; };

/** A window with one page that has loaded, in use, and another window. */
struct Desk
{
    test::FakeWebViews views;
    qint64 clock = 100000;
    const WebView* selected = nullptr;
    Window window;
    Window other;
    PaceKeeper keeper { [this](const WebView& view) { return &view == selected; }, [this] { return clock; } };
    std::unique_ptr<Page> page = std::make_unique<Page>(views, app(u"a"_s));

    Desk()
    {
        new QHBoxLayout(&window);
        for (Window* one : { &window, &other })
        {
            one->resize(300, 200);
            one->show();
            use(*one);                                      // The window manager gives the keyboard to each, sooner or later.
        }
        selected = page.get();
        keeper.add(*page);
        window.layout()->addWidget(page->widget());
        page->reportLoading(false);
        use(window);
        after(UseGraceMs);
    }
    /** Until it stays so: on its way the keyboard may be nowhere for a moment, or go to and fro. */
    void use(QWidget& which)
    {
        which.activateWindow();
        QElapsedTimer steady;
        QVERIFY(QTest::qWaitFor([&]
        {
            if (!which.isActiveWindow()) { steady.invalidate(); }
            else if (!steady.isValid()) { steady.start(); }
            return steady.isValid() && steady.elapsed() >= 50;
        }));
    }
    void after(qint64 ms)
    {
        QCoreApplication::processEvents();
        clock += ms;
        keeper.review();
        QCoreApplication::processEvents();                  // The answer to a question counts in the next round.
    }
    Pace pace() const { return page->paces.last(); }
};

} // namespace

class PaceKeeperTest : public QObject
{
    Q_OBJECT

private slots:
    void cleanup() { screens::goToDesktop(0); }

    void slowsWhenTheWindowIsLeftAndLetsGoAtOnce()
    {
        Desk desk;
        desk.after(60000);
        QCOMPARE(desk.page->paces, QList<Pace> { Pace::Full });
        QCOMPARE(desk.page->questions, 0);                  // A page in use is never asked.
        emit desk.page->used();
        desk.use(desk.other);
        desk.after(UseGraceMs - 1);
        QCOMPARE(desk.pace(), Pace::Full);
        desk.after(1);
        QCOMPARE(desk.pace(), Pace::Slow);
        QCOMPARE(desk.page->questions, 1);
        emit desk.page->used();
        QCOMPARE(desk.pace(), Pace::Full);
        desk.after(UseGraceMs);
        QCOMPARE(desk.pace(), Pace::Slow);
        desk.use(desk.window);
        QCOMPARE(desk.pace(), Pace::Full);
        QCOMPARE(desk.page->paces, (QList<Pace> { Pace::Full, Pace::Slow, Pace::Full, Pace::Slow, Pace::Full }));
    }

    void anotherProgramHasTheKeyboard()
    {
#ifndef COMMSHUB_TEST_SCREENS
        QSKIP("Qt's private headers are missing here");
#endif
        Desk desk;
        screens::keyboardElsewhere();
        desk.after(UseGraceMs);
        QCOMPARE(desk.pace(), Pace::Slow);
        desk.use(desk.window);
        QCOMPARE(desk.pace(), Pace::Full);
    }

    /** A question of the page, and our settings: the person is still at this window. */
    void aDialogOfTheWindowIsNotAnotherWindow()
    {
        Desk desk;
        QDialog dialog(&desk.window);
        QDialog below(&dialog);
        for (QDialog* one : { &dialog, &below })
        {
            one->show();
            desk.use(*one);
            desk.after(60000);
            QCOMPARE(desk.pace(), Pace::Full);
        }
        desk.use(desk.other);
        desk.after(0);
        QCOMPARE(desk.pace(), Pace::Slow);
    }

    void theSwitchIsObeyedAtOnce()
    {
        Desk desk;
        desk.use(desk.other);
        desk.after(0);
        QCOMPARE(desk.pace(), Pace::Slow);
        desk.keeper.setMaySlow(false);
        QCOMPARE(desk.pace(), Pace::Full);
        const int questions = desk.page->questions;
        for (int round = 0; round < 20; ++round) { emit desk.page->pictureHeld(); desk.after(5000); }
        QCOMPARE(desk.pace(), Pace::Full);
        QCOMPARE(desk.page->questions, questions);          // Nobody needs to know.
        desk.keeper.setMaySlow(true);
        desk.after(0);
        QCOMPARE(desk.pace(), Pace::Slow);
        desk.selected = nullptr;
        desk.keeper.setMaySlow(false);
        QCOMPARE(desk.pace(), Pace::Hidden);                // That is not the switch's business.
    }

    void aQuietPageIsAskedOnceAndNothingTicks()
    {
        Desk desk;
        desk.use(desk.other);
        desk.after(0);
        QCOMPARE(desk.pace(), Pace::Slow);
        QCOMPARE(desk.page->questions, 1);
        for (const QTimer* timer : desk.keeper.findChildren<QTimer*>()) { QVERIFY(!timer->isActive()); }
        for (int minute = 0; minute < 60; ++minute) { desk.after(60000); }
        QCOMPARE(desk.pace(), Pace::Slow);
        QCOMPARE(desk.page->questions, 1);
    }

    /** It moves for the first time in an hour. That may be a film, so it is asked with the first picture. */
    void aQuietPageThatStartsToMoveIsAskedAtOnce()
    {
        Desk desk;
        desk.use(desk.other);
        desk.after(3600000);
        QCOMPARE(desk.pace(), Pace::Slow);
        desk.after(3600000);
        desk.page->guest.watching = true;
        emit desk.page->pictureHeld();
        desk.after(0);
        QCOMPARE(desk.pace(), Pace::Full);
        QCOMPARE(desk.page->questions, 2);
    }

    void aPageThatGoesOnDrawingIsAskedNowAndThen()
    {
        Desk desk;
        desk.use(desk.other);
        desk.after(0);
        for (int step = 0; step < 100; ++step) { emit desk.page->pictureHeld(); desk.after(300); } // Thirty seconds.
        QVERIFY2(desk.page->questions >= 9 && desk.page->questions <= 12, qPrintable(QString::number(desk.page->questions)));
        QCOMPARE(desk.pace(), Pace::Slow);
        desk.page->guest.watching = true;
        for (int step = 0; step < 11; ++step) { emit desk.page->pictureHeld(); desk.after(300); }
        QCOMPARE(desk.pace(), Pace::Full);                  // The film that began is let go within 3.3 s.
        desk.page->guest.watching = false;
        desk.after(10000);
        QCOMPARE(desk.pace(), Pace::Slow);
    }

    void whatIsWorkingIsNotSlowed_data()
    {
        QTest::addColumn<std::function<void(Page&)>>("work");
        const auto row = [](const char* name, std::function<void(Page&)> work) { QTest::newRow(name) << std::move(work); };
        row("a call or a stream", [](Page& page) { page.guest.captures = 1; });
        row("a film", [](Page& page) { page.guest.watching = true; });
        row("typed text", [](Page& page) { page.guest.draft = true; });
        row("no answer", [](Page& page) { page.guest.answered = false; });
        row("no answer yet", [](Page& page) { page.reply = Page::Reply::Later; });
        row("sound", [](Page& page) { page.reportAudible(true); });
        row("it loads", [](Page& page) { page.reportLoading(true); });
        row("full screen", [](Page& page) { emit page.fullScreenChanged(true); });
    }
    void whatIsWorkingIsNotSlowed()
    {
        QFETCH(const std::function<void(Page&)>, work);
        Desk desk;
        work(*desk.page);
        desk.use(desk.other);
        for (int second = 0; second < 100; ++second) { emit desk.page->pictureHeld(); desk.after(1000); }
        QCOMPARE(desk.page->paces, QList<Pace> { Pace::Full });

        // Nor hidden when the desktop shows nothing of its window: today's behaviour, whatever it costs.
        if (!canBeSeen(desk.window, false)) { QSKIP(OneDesktop); }
        for (int second = 0; second < 100; ++second) { desk.after(1000); }
        QCOMPARE(desk.page->paces, QList<Pace> { Pace::Full });
    }

    void soundAndANewDocumentLetGoAtOnce()
    {
        Desk desk;
        desk.use(desk.other);
        desk.after(0);
        QCOMPARE(desk.pace(), Pace::Slow);
        desk.page->reportAudible(true);
        QCOMPARE(desk.pace(), Pace::Full);
        desk.page->reportAudible(false);
        desk.after(0);
        QCOMPARE(desk.pace(), Pace::Slow);
        desk.page->reportLoading(true);
        QCOMPARE(desk.pace(), Pace::Full);
    }

    /** Pages show a message some pictures after it came. At five a second somebody would wait for it. */
    void newsIsDrawnQuickly()
    {
        Desk desk;
        desk.use(desk.other);
        desk.after(0);
        for (const bool isAlert : { false, true })
        {
            QCOMPARE(desk.pace(), Pace::Slow);
            const auto tell = [&] { if (isAlert) { desk.keeper.hasNews(*desk.page); } else { desk.page->reportTitle(u"(1) a"_s); } };
            tell();
            QCOMPARE(desk.pace(), Pace::Full);
            desk.after(399);
            QCOMPARE(desk.pace(), Pace::Full);
            desk.after(1);
            QCOMPARE(desk.pace(), Pace::Slow);
            // A title may blink all day. What is new then comes soon enough, and most of the time the page rests.
            for (int i = 0; i < 5; ++i)
            {
                tell();
                tell();
                desk.after(599);
                QCOMPARE(desk.pace(), Pace::Slow);
                desk.after(1);
                QCOMPARE(desk.pace(), Pace::Full);
                desk.after(400);
                QCOMPARE(desk.pace(), Pace::Slow);
            }
            desk.after(60000);
        }
        emit desk.page->used();
        desk.after(1000);
        desk.keeper.hasNews(*desk.page);                    // Who has just used it gets no less than usual.
        desk.after(UseGraceMs - 1001);
        QCOMPARE(desk.pace(), Pace::Full);
        desk.after(1);
        QCOMPARE(desk.pace(), Pace::Slow);

        desk.after(60000);
        desk.selected = nullptr;
        desk.after(0);
        desk.page->reportTitle(u"(3) a"_s);
        QCOMPARE(desk.pace(), Pace::Hidden);                // Nobody sees it.
    }

    void aLateAnswerDoesNoHarm()
    {
        Desk desk;
        auto& waiting = desk.views.unanswered;
        desk.page->reply = Page::Reply::Later;
        desk.use(desk.other);
        desk.after(0);
        QCOMPARE(waiting.size(), 1);
        desk.use(desk.window);
        waiting.takeFirst()(GuestState { true });
        desk.after(0);
        QCOMPARE(desk.pace(), Pace::Full);                  // In use again by the time the answer comes.

        // An answer from before the new document says nothing about it.
        desk.use(desk.other);
        desk.after(0);
        QCOMPARE(waiting.size(), 1);
        desk.page->reportLoading(true);
        desk.page->reportLoading(false);
        QCOMPARE(waiting.size(), 2);                        // It is asked itself.
        waiting.takeFirst()(GuestState { true });
        desk.after(0);
        QCOMPARE(desk.pace(), Pace::Full);
        waiting.takeFirst()(GuestState { true });
        desk.after(0);
        QCOMPARE(desk.pace(), Pace::Slow);

        // The page is gone when it answers.
        desk.page->reportLoading(true);
        desk.page->reportLoading(false);
        QCOMPARE(waiting.size(), 1);
        desk.page.reset();
        waiting.takeFirst()(GuestState { true });
        desk.after(60000);
    }

    /** Exactly one page of a window thinks that it is seen, however fast the apps are switched. */
    void theOpenAppIsTheOneThatIsSeen()
    {
        Desk desk;
        std::vector<std::unique_ptr<Page>> pages;
        for (int number = 0; number < 10; ++number)
        {
            pages.push_back(std::make_unique<Page>(desk.views, app(QString::number(number))));
            desk.keeper.add(*pages.back());
            QCOMPARE(pages.back()->paces, QList<Pace> { Pace::Hidden }); // Told before it loads anything.
            pages.back()->widget()->hide();
            desk.window.layout()->addWidget(pages.back()->widget());
        }
        QRandomGenerator random(7);
        Page* shown = desk.page.get();
        for (int step = 0; step < 500; ++step)
        {
            shown->widget()->hide();
            shown = pages[random.bounded(int(pages.size()))].get();
            desk.selected = shown;
            desk.keeper.review();
            shown->widget()->show();
            if (random.bounded(4) == 0) { desk.use(random.bounded(2) == 0 ? desk.window : desk.other); }
            desk.after(random.bounded(5000));
            for (const auto& page : pages) { QCOMPARE(page->paces.last() != Pace::Hidden, page.get() == shown); }
            QCOMPARE(desk.pace(), Pace::Hidden);
        }
        for (const auto& page : pages) { QVERIFY(page->paces.size() > 20); }
    }

    /** With the dock an app is chosen without giving the keyboard to its page. */
    void anAppThatWasJustChosenRunsAtFullSpeed()
    {
        Desk desk;
        desk.selected = nullptr;
        desk.use(desk.other);
        desk.after(60000);
        QCOMPARE(desk.pace(), Pace::Hidden);
        desk.selected = desk.page.get();
        desk.after(0);
        QCOMPARE(desk.pace(), Pace::Full);
        desk.after(UseGraceMs - 1);
        QCOMPARE(desk.pace(), Pace::Full);
        desk.after(1);
        QCOMPARE(desk.pace(), Pace::Slow);
    }

    void hiddenInAClosedOrMinimisedWindow()
    {
        Desk desk;
        const auto settles = [&](Pace pace) { return QTest::qWaitFor([&] { desk.after(0); return desk.pace() == pace; }, 2000); };
        desk.window.hide();
        QCoreApplication::processEvents();
        QCOMPARE(desk.pace(), Pace::Hidden);
        desk.window.show();
        desk.after(0);
        QCOMPARE(desk.pace(), Pace::Full);
        QVERIFY(QTest::qWaitForWindowExposed(&desk.window));
        desk.window.showMinimized();
        QVERIFY(settles(Pace::Hidden));
        QTest::qWait(100);                                  // A window manager answers late, and more than once.
        desk.window.showNormal();
        QVERIFY(settles(Pace::Full));
        QCOMPARE(desk.page->questions, 0);                  // Who has just come back is not asked: this is use.

        // Its own film has a window of its own.
        emit desk.page->fullScreenChanged(true);
        desk.window.hide();
        desk.after(60000);
        QCOMPARE(desk.pace(), Pace::Full);
        emit desk.page->fullScreenChanged(false);
        QCOMPARE(desk.pace(), Pace::Hidden);
    }

    /** On Wayland a window on another desktop or minimised stays "visible": only the pictures it is allowed to draw stop. */
    void hiddenWhenTheDesktopShowsNothingOfIt()
    {
        Desk desk;
        if (!canBeSeen(desk.window, false)) { QSKIP(OneDesktop); }
        desk.after(UnseenGraceMs - 1);
        QCOMPARE(desk.pace(), Pace::Full);
        QVERIFY(canBeSeen(desk.window, true));              // A short look elsewhere.
        QVERIFY(canBeSeen(desk.window, false));
        desk.after(UnseenGraceMs - 1);
        QCOMPARE(desk.pace(), Pace::Full);
        desk.after(1);
        QCOMPARE(desk.pace(), Pace::Hidden);
        QVERIFY(canBeSeen(desk.window, true));
        QCOMPARE(desk.pace(), Pace::Full);                  // Before anything is painted.

        // Qt puts another window in its place, for example when the first web page comes into it.
        const QPointer<QWindow> before = desk.window.windowHandle();
        desk.window.hide();
        desk.window.destroy();
        desk.window.show();
        desk.after(0);
        QVERIFY(!before && desk.window.windowHandle());
        QVERIFY(canBeSeen(desk.window, false));
        desk.after(UnseenGraceMs);
        QCOMPARE(desk.pace(), Pace::Hidden);
        QVERIFY(canBeSeen(desk.window, true));
        QCOMPARE(desk.pace(), Pace::Full);
    }

    /** Qt makes a page visible when its widget is shown, and does not know better. */
    void aPageShownInAnUnseenWindowIsToldAgain()
    {
        Desk desk;
        if (!canBeSeen(desk.window, false)) { QSKIP(OneDesktop); }
        desk.after(UnseenGraceMs);
        QCOMPARE(desk.pace(), Pace::Hidden);
        const auto told = desk.page->paces.size();
        desk.page->widget()->hide();
        desk.page->widget()->show();
        desk.after(0);
        QCOMPARE(desk.page->paces.size(), told + 1);
        QCOMPARE(desk.pace(), Pace::Hidden);
    }

    /** Some desktops say of a window in plain sight that nothing of it is shown. */
    void whoeverClicksInAnUnseenWindowSeesIt()
    {
        Desk desk;
        if (!canBeSeen(desk.window, false)) { QSKIP(OneDesktop); }
        desk.after(UnseenGraceMs);
        QCOMPARE(desk.pace(), Pace::Hidden);
        emit desk.page->used();
        QCOMPARE(desk.pace(), Pace::Full);                  // At once: the engine drops a click on a hidden page.
        desk.after(UnseenGraceMs - 1);
        QCOMPARE(desk.pace(), Pace::Full);
        desk.after(1);
        QCOMPARE(desk.pace(), Pace::Hidden);
    }

    void followsThePageIntoAnotherWindow()
    {
        Desk desk;
        QWidget second;
        new QHBoxLayout(&second);
        desk.use(desk.other);
        desk.after(0);
        QCOMPARE(desk.pace(), Pace::Slow);
        second.layout()->addWidget(desk.page->widget());
        second.show();
        desk.use(second);
        QCOMPARE(desk.pace(), Pace::Full);
        desk.window.hide();
        desk.after(60000);
        QCOMPARE(desk.pace(), Pace::Full);
        if (!canBeSeen(second, false)) { QSKIP(OneDesktop); }
        desk.after(UnseenGraceMs);
        QCOMPARE(desk.pace(), Pace::Hidden);
    }
};

int main(int argc, char** argv)
{
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM") && !qEnvironmentVariableIsSet("DISPLAY")) { qputenv("QT_QPA_PLATFORM", "offscreen"); }
    QApplication app(argc, argv);
    PaceKeeperTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "tst_app_pace.moc"
