/**
 * @file tst_ui_layerstage.cpp
 * @brief The dock's rules on a Wayland desktop with wlr-layer-shell, against a shell that writes down what it is told.
 *
 * What the module does with a real desktop is tested in tests/wayland.
 */
#include "Screens.h"
#include "boxes/Sheet.h"
#include "platform/dock/LayerStage.h"
#include "platform/dock/Stages.h"

#include <QDialog>
#include <QFile>
#include <QLibraryInfo>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace hub;
using namespace Qt::StringLiterals;
using layer::Keys;
using layer::Layer;
using layer::Place;

namespace
{

const screens::Screen Left { u"left"_s, { 0, 0, 1920, 1080 } };
const screens::Screen Right { u"right"_s, { 1920, 0, 1920, 1080 }, 144 };

struct FakeShell : layer::Shell
{
    struct Told
    {
        const QWindow* window;
        Place place;
        bool visible;                                       ///< The window, at that moment.
    };
    bool available() const override { return true; }
    bool givesKeysAtOnce() const override { return atOnce; }
    void place(QWindow& window, const Place& place) override
    {
        told.append({ &window, place, window.isVisible() });
        if (place.screen && window.screen() != place.screen) { window.setScreen(place.screen); }
    }
    void resize(QWindow& window, const QSize& size) override { resized.append({ &window, size }); }
    void putUpAgain(QWindow& window) override { again.append(&window); }
    void release(QWindow& window) override { released.append(&window); }
    void askRoom(QScreen& screen, std::function<void(QSize)> answer) override { asked.append({ screen.name(), std::move(answer) }); }

    bool watchFilm(QScreen* screen, std::function<void(bool)> tell) override
    {
        film = screen && knowsFilms ? std::move(tell) : nullptr;
        return bool(film);
    }

    /** What the desktop says to every question so far. */
    void answer(QSize room)
    {
        for (const auto& question : std::exchange(asked, {})) { question.second(room); }
    }
    QList<Keys> keysOf(const QWidget& window) const
    {
        QList<Keys> all;
        for (const Told& one : told) { if (one.window == window.windowHandle()) { all.append(one.place.keys); } }
        return all;
    }
    Place last(const QWidget& window) const
    {
        for (auto one = told.crbegin(); one != told.crend(); ++one) { if (one->window == window.windowHandle()) { return one->place; } }
        return {};
    }

    bool atOnce = false;                                    ///< Like KWin.
    bool knowsFilms = false;                                ///< Like Sway.
    std::function<void(bool)> film;                         ///< Whoever wants to know.
    QList<Told> told;
    QList<QPair<const QWindow*, QSize>> resized;
    QList<const QWindow*> again;
    QList<const QWindow*> released;
    QList<QPair<QString, std::function<void(QSize)>>> asked;
};

/** A dock of a page and a strip above it. */
struct Dock
{
    explicit Dock(bool likeKWin = false)
    {
        auto made = std::make_unique<FakeShell>();
        made->atOnce = likeKWin;
        shell = made.get();
        stage = makeLayerStage(screens, std::move(made));
        page->setObjectName("page"_L1);
        strip->setObjectName("strip"_L1);
        DockStage::dress(*page, true);
        DockStage::dress(*strip, false);
    }
    QList<DockStage::Piece> pieces() const
    {
        return { { .window = page.get(), .spot = { {}, corner }, .size = size, .inset = { 56, 18 }, .takesKeys = true },
                 { .window = strip.get(), .spot = { {}, corner }, .size = { 56, 300 }, .inset = { 0, 18 } } };
    }
    void show() { stage->arrange(pieces()); }
    /** Shown, measured and painted. */
    bool open()
    {
        show();
        shell->answer({ 1920, 1040 });
        return QTest::qWaitForWindowExposed(page.get()) && QTest::qWaitFor([this] { return shell->atOnce || shell->last(*page).keys == Keys::OnClick; });
    }

    DockCorner corner = DockCorner::BottomRight;
    QSize size { 400, 300 };
    ScreenWatch screens;
    FakeShell* shell = nullptr;                             // The stage's own.
    std::unique_ptr<QWidget> page = std::make_unique<QWidget>();
    std::unique_ptr<QWidget> strip = std::make_unique<QWidget>();
    std::unique_ptr<DockStage> stage;
};

/** Hears what the stage lets through: installed before the stage's own filter, it is asked after it. */
struct Listener : QObject
{
    QList<QEvent::Type> heard;
    bool eventFilter(QObject*, QEvent* event) override
    {
        heard.append(event->type());
        return false;
    }
};

} // namespace

class TestLayerStage : public QObject
{
    Q_OBJECT

private slots:
    void init()
    {
        if (!screens::set({ Left })) { QSKIP("This Qt cannot add screens."); }
    }

    void aModuleThatDoesNotFitIsAReason()
    {
        const QTemporaryDir folder;
        QVERIFY(!loadLayerShell(folder.filePath(u"missing.so"_s)));
        QFile text(folder.filePath(u"text.so"_s));
        QVERIFY(text.open(QIODevice::WriteOnly) && text.write("no library") > 0);
        text.close();
        QVERIFY(!loadLayerShell(text.fileName()));
        QVERIFY(!loadLayerShell(QLibraryInfo::path(QLibraryInfo::LibrariesPath) + u"/libQt6Core.so.6"_s)); // One without our function.

        ScreenWatch screens;
        QString problem;
        QVERIFY(!createLayerStage(screens, problem));       // Missing, or not for the platform of this test.
        QVERIFY(problem.contains(u"another version of Qt"_s));
    }

    void theRoomIsAskedFirst()
    {
        Dock dock;
        QSignalSpy changed(dock.stage.get(), &DockStage::changed);
        QCOMPARE(dock.stage->freeArea(*screens::named(Left.name)), Left.area);
        dock.show();
        dock.show();
        QVERIFY(!dock.page->isVisible() && !dock.strip->isVisible());
        QCOMPARE(dock.shell->asked.size(), 1);              // Not once more for every arrange().

        dock.shell->answer({ 1920, 1040 });
        QCOMPARE(changed.count(), 1);
        QCOMPARE(dock.stage->freeArea(*screens::named(Left.name)), QRect(0, 0, 1920, 1040));
        QVERIFY(dock.page->isVisible() && dock.strip->isVisible());
        QCOMPARE(dock.page->geometry(), QRect(1920 - 56 - 400, 1040 - 18 - 300, 400, 300));

        // Asked again when something is put up, and the same answer changes nothing.
        QCOMPARE(dock.shell->asked.size(), 1);
        dock.shell->answer({ 1920, 1040 });
        QCOMPARE(changed.count(), 1);
    }

    void aDesktopThatDoesNotSayTheRoomGetsTheDockToo()
    {
        Dock dock;
        dock.show();
        dock.shell->answer({});
        QVERIFY(dock.page->isVisible());
        QCOMPARE(dock.stage->freeArea(*screens::named(Left.name)), Left.area);
        dock.shell->answer({ 5000, 4000 });                 // Nor may it be more than there is.
        QCOMPARE(dock.stage->freeArea(*screens::named(Left.name)), Left.area);
    }

    void windowsArePlacedBeforeTheyAreShown()
    {
        Dock dock;
        dock.show();
        dock.shell->answer({ 1920, 1040 });
        QCOMPARE(dock.shell->told.size(), 2);
        const Place page { screens::named(Left.name), Qt::RightEdge | Qt::BottomEdge, { 56, 18, 56, 18 }, Keys::Never, Layer::Top };
        QCOMPARE(dock.shell->told[0].window, dock.page->windowHandle()); // The first of the list is the lowest.
        QVERIFY(dock.shell->told[0].place == page);
        QVERIFY(!dock.shell->told[0].visible);
        QCOMPARE(dock.shell->told[1].window, dock.strip->windowHandle());
        QCOMPARE(dock.shell->told[1].place.inset, QMargins(0, 18, 0, 18));
        QCOMPARE(dock.shell->told[1].place.keys, Keys::Never);
        QVERIFY(!dock.stage->canPullLive());
    }

    void nothingIsSaidWithoutNeed()
    {
        // Sway takes the keyboard from the page with everything it is told.
        Dock dock;
        QVERIFY(dock.open());
        const qsizetype told = dock.shell->told.size();
        dock.show();
        dock.show();
        QCOMPARE(dock.shell->told.size(), told);
        QVERIFY(dock.shell->resized.isEmpty());
    }

    void aClickMayGiveTheKeyboardOnceThePageIsThere()
    {
        Dock dock;
        QVERIFY(dock.open());
        QCOMPARE(dock.shell->keysOf(*dock.page), QList({ Keys::Never, Keys::OnClick }));
        QTest::mouseClick(dock.page->windowHandle(), Qt::LeftButton, {}, QPoint(5, 5));
        QCOMPARE(dock.shell->keysOf(*dock.page), QList({ Keys::Never, Keys::OnClick })); // The desktop does the rest.
        for (const Keys keys : dock.shell->keysOf(*dock.strip)) { QCOMPARE(keys, Keys::Never); }

        // Each time it opens it is quiet first.
        dock.stage->arrange({});
        dock.shell->told.clear();
        dock.show();
        QTRY_COMPARE(dock.shell->keysOf(*dock.page), QList({ Keys::Never, Keys::OnClick }));
    }

    void withKWinTheWishWaitsForThePress()
    {
        Dock dock(true);
        QVERIFY(dock.open());
        QTest::qWait(50);
        QCOMPARE(dock.shell->keysOf(*dock.page), QList({ Keys::Never }));
        QTest::mouseClick(dock.page->windowHandle(), Qt::LeftButton, {}, QPoint(5, 5));
        QCOMPARE(dock.shell->keysOf(*dock.page), QList({ Keys::Never, Keys::OnClick }));
        // The user was elsewhere meanwhile: only a new wish brings it back.
        QTest::mouseClick(dock.page->windowHandle(), Qt::LeftButton, {}, QPoint(5, 5));
        QCOMPARE(dock.shell->keysOf(*dock.page), QList({ Keys::Never, Keys::OnClick, Keys::Never, Keys::OnClick }));
    }

    void aDesktopLikeKWinIsFoundByWhatItDoes_data()
    {
        QTest::addColumn<int>("mouse");
        QTest::newRow("the keyboard comes by itself") << 0;
        QTest::newRow("the user has clicked") << 1;
        QTest::newRow("the dock came under the mouse") << 2; // And the keyboard comes before the press is told.
    }
    void aDesktopLikeKWinIsFoundByWhatItDoes()
    {
        QFETCH(const int, mouse);
        Dock dock;
        dock.show();
        dock.shell->answer({ 1920, 1040 });
        if (mouse == 2) { screens::mouseOver(*dock.page->windowHandle()); }
        QVERIFY(dock.open());
        dock.shell->told.clear();
        if (mouse == 1) { QTest::mouseClick(dock.page->windowHandle(), Qt::LeftButton, {}, QPoint(5, 5)); }
        dock.page->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(dock.page.get()));
        QTest::qWait(50);
        if (mouse != 0) { QVERIFY(dock.shell->told.isEmpty()); return; }
        // Put up once more, which gives the keyboard back, and quiet from now on.
        QCOMPARE(dock.shell->keysOf(*dock.page), QList({ Keys::Never }));
        QVERIFY(!dock.shell->told.first().visible);
        QCOMPARE(dock.shell->told.size(), 2);               // With what stands above it.
        QVERIFY(dock.page->isVisible() && dock.strip->isVisible());
    }

    void anotherCornerIsPutUpAnew()
    {
        Dock dock;
        QVERIFY(dock.open());
        dock.shell->told.clear();
        dock.corner = DockCorner::TopLeft;
        dock.show();
        QCOMPARE(dock.shell->told.size(), 2);
        for (const FakeShell::Told& one : dock.shell->told)
        {
            QVERIFY(!one.visible);
            QCOMPARE(one.place.corner, Qt::LeftEdge | Qt::TopEdge);
            QCOMPARE(one.place.keys, Keys::Never);
        }
        QVERIFY(dock.page->isVisible() && dock.strip->isVisible());
    }

    void anotherSizeIsAskedForAndTheMoveWaits()
    {
        Dock dock;
        QVERIFY(dock.open());
        const QRect before = dock.page->geometry();
        dock.shell->told.clear();
        dock.size = { 500, 600 };
        dock.show();
        QVERIFY(dock.shell->told.isEmpty());                // Same corner, same distance.
        QCOMPARE(dock.shell->resized.size(), 1);
        QCOMPARE(dock.shell->resized.first().second, dock.size);
        QCOMPARE(dock.page->geometry(), before);
        dock.page->resize(dock.size);                       // Now the desktop has agreed.
        QTRY_COMPARE(dock.page->geometry(), QRect(1920 - 56 - 500, 1040 - 18 - 600, 500, 600));
        QCOMPARE(dock.shell->resized.size(), 1);
    }

    void aSmallerWindowIsPutUpAnewButNotWithKWin()
    {
        for (const bool kwin : { false, true })
        {
            Dock dock(kwin);
            QVERIFY(dock.open());
            dock.shell->told.clear();
            dock.size = { 400, 200 };
            dock.show();
            QCOMPARE(dock.shell->resized.size(), kwin ? 1 : 0);
            QCOMPARE(dock.shell->told.size(), kwin ? 0 : 2);
        }
    }

    void onlyAnotherScaleMakesTheWindowAnew()
    {
        screens::set({ Left, Right });
        Dock dock;
        QVERIFY(dock.open());
        Listener listener;
        dock.page->windowHandle()->installEventFilter(&listener);
        const auto surfaces = [&] { return std::ranges::count(listener.heard, QEvent::PlatformSurface); };
        dock.stage->arrange({});
        dock.show();
        dock.corner = DockCorner::TopLeft;
        dock.show();
        QCOMPARE(surfaces(), 0);                            // This is what left an empty window behind.

        // A dialog above it is not closed by it: it has not been answered.
        Sheet sheet(dock.page.get());
        QSignalSpy answered(&sheet, &QDialog::finished);
        sheet.open();
        QCOMPARE(sheet.windowHandle()->transientParent(), dock.page->windowHandle());
        dock.stage->setHome(ScreenWatch::idOf(*screens::named(Right.name)));
        dock.show();
        dock.shell->answer({ 1280, 700 });
        QCOMPARE(surfaces(), 2);                            // One goes, one comes.
        QCOMPARE(dock.page->screen(), screens::named(Right.name));
        QVERIFY(dock.page->isVisible());
        QVERIFY(sheet.isVisible() && answered.isEmpty());
        QCOMPARE(sheet.windowHandle()->transientParent(), dock.page->windowHandle());
    }

    void windowsLeaveBeforeTheirScreen()
    {
        screens::set({ Left, Right });
        Dock dock;
        dock.stage->setHome(ScreenWatch::idOf(*screens::named(Right.name)));
        dock.show();
        dock.shell->answer({ 1280, 700 });
        QVERIFY(dock.page->isVisible());
        dock.shell->asked.clear();                          // Nobody answers for a screen that has gone.
        connect(dock.stage.get(), &DockStage::changed, this, [&] { dock.show(); });
        screens::set({ Left });
        QVERIFY(!dock.page->isVisible() && !dock.strip->isVisible());

        QTRY_COMPARE(dock.shell->asked.size(), 1);          // What was measured on the old screens is void.
        QCOMPARE(dock.shell->asked.first().first, Left.name);
        dock.shell->answer({ 1920, 1040 });
        QVERIFY(dock.page->isVisible());
        QCOMPARE(dock.shell->last(*dock.page).screen, screens::named(Left.name));
        disconnect(dock.stage.get(), nullptr, this, nullptr);
    }

    void layersFollowWhatIsAsked()
    {
        Dock dock;
        QVERIFY(dock.open());
        Sheet sheet(dock.page.get());
        sheet.open();
        const auto all = [&](Layer layer)
        {
            return dock.shell->last(*dock.page).layer == layer && dock.shell->last(*dock.strip).layer == layer && dock.shell->last(sheet).layer == layer;
        };
        QVERIFY(all(Layer::Top));                           // Above windows, under films.
        dock.stage->call();
        QVERIFY(all(Layer::Overlay));
        emit qGuiApp->focusWindowChanged(nullptr);
        QVERIFY(all(Layer::Top));
        dock.stage->standBack(true);
        QVERIFY(all(Layer::Bottom));
        dock.stage->standBack(false);
        QVERIFY(all(Layer::Top));
        QVERIFY(dock.shell->again.isEmpty());               // Nothing of it needs a new window.
        dock.stage->call();
        dock.stage->arrange({ dock.pieces().last() });      // Folded: only a small piece is left.
        QCOMPARE(dock.shell->last(*dock.strip).layer, Layer::Top);
    }

    /** A click on an alert shows the dock while nothing is in its way, and hours later a film starts. */
    void aCallIsForTheFilmThatIsThere()
    {
        Dock dock;
        dock.shell->knowsFilms = true;
        QVERIFY(dock.open());
        const auto layer = [&] { return dock.shell->last(*dock.page).layer; };
        const auto say = [&](bool film) { const auto tell = dock.shell->film; tell(film); };
        QVERIFY(!dock.shell->film);
        dock.stage->call();
        QCOMPARE(layer(), Layer::Top);                      // Not known yet.
        say(false);
        QCOMPARE(layer(), Layer::Top);
        QVERIFY(!dock.shell->film);
        dock.stage->call();
        say(true);
        QCOMPARE(layer(), Layer::Overlay);
        QCOMPARE(dock.shell->last(*dock.strip).layer, Layer::Overlay);
        say(false);
        QCOMPARE(layer(), Layer::Top);
        QVERIFY(!dock.shell->film);
        dock.stage->call();
        say(true);
        dock.stage->arrange({ dock.pieces().last() });
        QCOMPARE(dock.shell->last(*dock.strip).layer, Layer::Top);
        QVERIFY(!dock.shell->film);
        dock.show();
        QCOMPARE(layer(), Layer::Top);
    }

    void aPanelCannotPushTheDockAway()
    {
        Dock dock;
        const auto place = [&](const QWidget& window) { return dock.shell->last(window); };
        dock.show();
        dock.shell->answer({ 1920, 20 });                   // One that says it needs nearly all of the screen.
        QCOMPARE(dock.stage->freeArea(*dock.stage->screen()), Left.area);
        QVERIFY(!place(*dock.page).besidePanels && !place(*dock.strip).besidePanels);
        Sheet sheet(dock.page.get());
        sheet.open();
        QVERIFY(!place(sheet).besidePanels);
        dock.shell->answer({ 1920, 1040 });
        QVERIFY(place(*dock.page).besidePanels && place(*dock.strip).besidePanels && place(sheet).besidePanels);
        QCOMPARE(dock.stage->freeArea(*dock.stage->screen()).height(), 1040);
    }

    void aDialogStandsAboveThePage()
    {
        Dock dock;
        QVERIFY(dock.open());
        const QRect page = dock.page->geometry();
        Sheet sheet(dock.page.get());
        sheet.resize(200, 100);
        sheet.open();
        const QRect at = sheet.geometry();
        QCOMPARE(at.topLeft(), page.topLeft() + QPoint(100, 88));
        const Place place = dock.shell->last(sheet);
        QCOMPARE(place.corner, Qt::RightEdge | Qt::BottomEdge);
        QCOMPARE(place.inset, QMargins(at.x(), at.y(), 1920 - at.x() - 200, 1040 - at.y() - 100));

        sheet.resize(200, 150);                             // Down, not up from the corner that it hangs in.
        QTRY_COMPARE(dock.shell->last(sheet).inset.bottom(), 1040 - at.y() - 150);
        QCOMPARE(dock.shell->last(sheet).inset.top(), at.y());

        const QWindow* const handle = sheet.windowHandle();
        QVERIFY(dock.shell->released.isEmpty());
        sheet.close();
        QCOMPARE(dock.shell->released, QList({ handle }));  // Next time it may belong to the full window.
        dock.shell->told.clear();
        dock.corner = DockCorner::TopLeft;
        dock.show();
        QCOMPARE(dock.shell->told.size(), 2);               // The page and the strip.
    }

    void aDialogGetsTheKeyboardOnlyWhereTheUserIs_data()
    {
        QTest::addColumn<bool>("kwin");
        QTest::addColumn<bool>("here");
        QTest::addColumn<QList<Keys>>("keys");
        // Never for itself alone: with Sway and labwc nothing could be typed into any other program until it is answered.
        QTest::newRow("Sway, the user is here") << false << true << QList({ Keys::OnClick });
        QTest::newRow("Sway, the user is elsewhere") << false << false << QList({ Keys::Never, Keys::OnClick });
        QTest::newRow("KWin, the user is here") << true << true << QList({ Keys::OnClick });
        QTest::newRow("KWin, the user is elsewhere") << true << false << QList({ Keys::Never });
    }
    void aDialogGetsTheKeyboardOnlyWhereTheUserIs()
    {
        QFETCH(const bool, kwin);
        QFETCH(const bool, here);
        QFETCH(const QList<Keys>, keys);
        Dock dock(kwin);
        QVERIFY(dock.open());
        dock.page->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(dock.page.get()));
        if (!here) { screens::keyboardElsewhere(); }
        QCOMPARE(qGuiApp->focusWindow() != nullptr, here);
        Sheet sheet(dock.page.get());
        sheet.open();
        QVERIFY(QTest::qWaitForWindowExposed(&sheet));
        QTest::qWait(50);
        QCOMPARE(dock.shell->keysOf(sheet), keys);
        if (keys.last() == Keys::OnClick) { return; }
        screens::keyboardElsewhere();                       // This platform gives it to every window that is shown.
        QTest::mouseClick(sheet.windowHandle(), Qt::LeftButton, {}, QPoint(5, 5));
        QCOMPARE(dock.shell->keysOf(sheet).last(), Keys::OnClick);
    }

    void thePageRestsUnderItsDialog()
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
        QVERIFY(dock.open());
        const auto click = [&] { QTest::mouseClick(page.windowHandle(), Qt::LeftButton, {}, QPoint(5, 5)); return page.presses; };
        QCOMPARE(click(), 1);
        Sheet sheet(dock.page.get());
        sheet.open();
        QCOMPARE(click(), 1);
        sheet.close();
        QCOMPARE(click(), 2);
    }

    void aDialogStaysBesideThePanels()
    {
        Dock dock;
        dock.size = { 400, 1000 };
        QVERIFY(dock.open());
        QDialog tall(dock.page.get());                      // Qt puts it into the middle of the page.
        tall.resize(200, 1100);
        tall.open();
        QTRY_COMPARE(dock.shell->last(tall).inset.top(), 0);
        QCOMPARE(dock.shell->last(tall).inset.bottom(), 1040 - tall.height());
    }

    void nobodyElseMovesADialog()
    {
        // Qt's side of a dialog that comes up on the second screen says that it is in the corner there.
        QVERIFY(screens::set({ Left, { u"second"_s, Right.area } }));
        Dock dock;
        dock.stage->setHome(ScreenWatch::idOf(*screens::named(u"second"_s)));
        QVERIFY(dock.open());
        QTRY_VERIFY(Right.area.contains(dock.page->geometry()));
        Sheet sheet(dock.page.get());
        sheet.resize(200, 100);
        connect(&sheet, &Sheet::arriving, &sheet, [&] { sheet.move(dock.page->pos() + QPoint(24, 30)); });
        sheet.open();
        QTest::qWait(50);
        const Place place = dock.shell->last(sheet);
        QCOMPARE(place.inset.left(), dock.page->x() + 24 - 1920);
        QCOMPARE(place.inset.top(), dock.page->y() + 30);
        screens::movedTo(*sheet.windowHandle(), Right.area.topLeft());
        QTest::qWait(50);
        QCOMPARE(dock.shell->last(sheet).inset, place.inset);
        QCOMPARE(sheet.pos(), dock.page->pos() + QPoint(24, 30)); // Its menus open beside it.
        sheet.move(dock.page->pos() + QPoint(24, 10));      // The dialog itself, because it has grown.
        QTRY_COMPARE(dock.shell->last(sheet).inset.top(), dock.page->y() + 10);
    }

    void aDialogFollowsThePageWithoutAnAnswer()
    {
        // A dialog that is hidden gives its answer, and a page's question waits for it in exec().
        Dock dock;
        QVERIFY(dock.open());
        Sheet sheet(dock.page.get());
        sheet.resize(200, 100);
        connect(&sheet, &Sheet::arriving, &sheet, [&] { sheet.move(dock.page->pos() + QPoint(24, 30)); }); // As a theme does.
        int answer = -1;
        QTimer::singleShot(0, &sheet, [&]
        {
            QVERIFY(sheet.isVisible());
            dock.corner = DockCorner::TopLeft;
            dock.show();
            QCOMPARE(dock.shell->again, QList<const QWindow*>({ sheet.windowHandle() }));
            QCOMPARE(dock.shell->last(sheet).corner, Qt::LeftEdge | Qt::TopEdge);
            QCOMPARE(sheet.pos(), dock.page->pos() + QPoint(24, 30));
            QVERIFY(sheet.isVisible());
            QCOMPARE(answer, -1);
            sheet.done(7);
        });
        QTimer::singleShot(2000, &sheet, &QDialog::reject); // For a test that fails above.
        answer = sheet.exec();
        QCOMPARE(answer, 7);
    }

    void aDialogThatTheDesktopClosesIsANo()
    {
        Dock dock;
        QVERIFY(dock.open());
        Sheet sheet(dock.page.get());
        QSignalSpy answered(&sheet, &QDialog::finished);
        sheet.open();
        dock.shell->dismissed(sheet.windowHandle());        // Alt+F4 in KDE.
        QVERIFY(answered.isEmpty());                        // The screen may be going.
        QTRY_COMPARE(answered.count(), 1);
        QCOMPARE(answered.first().first().toInt(), int(QDialog::Rejected));
    }

    void aDialogComesBackWithTheScreen()
    {
        screens::set({ Left, Right });
        Dock dock;
        dock.stage->setHome(ScreenWatch::idOf(*screens::named(Right.name)));
        dock.show();
        dock.shell->answer({ 1280, 700 });
        connect(dock.stage.get(), &DockStage::changed, this, [&] { dock.show(); });
        Sheet sheet(dock.page.get());
        QSignalSpy answered(&sheet, &QDialog::finished);
        sheet.open();
        dock.shell->asked.clear();
        for (const QWidget* one : { static_cast<QWidget*>(&sheet), dock.page.get(), dock.strip.get() }) { dock.shell->dismissed(one->windowHandle()); }
        QVERIFY(!dock.page->isVisible());
        screens::set({ Left });
        QTRY_COMPARE(dock.shell->asked.size(), 1);
        dock.shell->answer({ 1920, 1040 });
        QCOMPARE(dock.shell->again, QList<const QWindow*>({ sheet.windowHandle() }));
        QCOMPARE(dock.shell->last(sheet).screen, screens::named(Left.name));
        QTest::qWait(600);
        QVERIFY(sheet.isVisible() && answered.isEmpty());
        disconnect(dock.stage.get(), nullptr, this, nullptr);
    }

    void thePageGetsTheKeyboardBackFromItsDialog()
    {
        for (const bool here : { true, false })
        {
            Dock dock(true);
            QVERIFY(dock.open());
            QWidget other;
            other.show();
            Sheet sheet(dock.page.get());
            sheet.open();
            QWidget* const user = here ? static_cast<QWidget*>(&sheet) : &other;
            user->activateWindow();
            QTRY_COMPARE(qGuiApp->focusWindow(), user->windowHandle());
            dock.shell->told.clear();
            sheet.close();
            if (here) { QTRY_COMPARE(dock.shell->keysOf(*dock.page), QList({ Keys::OnClick })); }
            else { QTest::qWait(50); QVERIFY(dock.shell->keysOf(*dock.page).isEmpty()); } // Somebody is typing elsewhere.
        }
    }

    void aCallGoesToTheTopmostWindow()
    {
        Dock dock(true);
        QVERIFY(dock.open());
        Sheet sheet(dock.page.get());
        sheet.open();
        dock.shell->told.clear();
        dock.stage->call();
        QVERIFY(dock.shell->keysOf(*dock.page).count(Keys::OnClick) == 0);
        QCOMPARE(dock.shell->keysOf(sheet).last(), Keys::OnClick);
        QVERIFY(dock.shell->keysOf(sheet).contains(Keys::Never)); // KWin listens only to a change.
    }

    void aQuestionComesBackInFrontOfAPressedPage()
    {
        // KWin and Wayfire have put the page in front of it by then.
        Dock dock(true);
        QVERIFY(dock.open());
        QVERIFY(dock.shell->pressed);
        dock.shell->pressed(dock.page->windowHandle());     // Without a question a press is none of the stage's business.
        Sheet sheet(dock.page.get());
        sheet.open();
        QTest::qWait(50);
        QVERIFY(dock.shell->again.isEmpty());
        dock.shell->told.clear();
        dock.shell->pressed(sheet.windowHandle());
        dock.shell->pressed(dock.strip->windowHandle());
        QTest::qWait(50);
        QVERIFY(dock.shell->again.isEmpty());
        dock.shell->pressed(dock.page->windowHandle());
        QTRY_COMPARE(dock.shell->again, QList<const QWindow*> { sheet.windowHandle() });
        QCOMPARE(dock.shell->keysOf(sheet).last(), Keys::OnClick); // The user is here.
        QVERIFY(dock.shell->keysOf(*dock.page).isEmpty());
        QVERIFY(sheet.isVisible());

        sheet.hide();
        QDialog tool(dock.page.get());                      // One that lets the page be used may be behind it.
        tool.show();
        dock.shell->pressed(dock.page->windowHandle());
        QTest::qWait(50);
        QCOMPARE(dock.shell->again.size(), 1);
    }

    void nothingIsPaintedBeforeTheDesktopAgrees()
    {
        Dock dock;
        Listener listener;
        dock.page->winId();
        dock.page->installEventFilter(&listener);
        QVERIFY(dock.open());
        const auto request = [&]
        {
            listener.heard.clear();
            QEvent event(QEvent::UpdateRequest);
            QCoreApplication::sendEvent(dock.page.get(), &event);
            return listener.heard.contains(QEvent::UpdateRequest);
        };
        QVERIFY(dock.page->windowHandle()->isExposed() && request());
        dock.stage->arrange({});
        QTRY_VERIFY(!dock.page->windowHandle()->isExposed());
        QVERIFY(!request());
    }

    void theEndLeavesNothingBehind()
    {
        Dock dock;
        QVERIFY(dock.open());
        Sheet sheet(dock.page.get());
        sheet.open();
        dock.stage.reset();
        QVERIFY(!dock.page->isVisible() && !dock.strip->isVisible() && !sheet.isVisible());
        dock.page->show();                                  // They live on, as windows of nobody.
        QVERIFY(QTest::qWaitForWindowExposed(dock.page.get()));
    }

    void aDestroyedWindowIsForgotten()
    {
        Dock dock;
        QVERIFY(dock.open());
        dock.page.reset();
        dock.stage->standBack(true);                        // Goes through all of them.
        QCOMPARE(dock.shell->last(*dock.strip).layer, Layer::Bottom);
        dock.stage->arrange({});
        QVERIFY(!dock.strip->isVisible());
    }
};

QTEST_MAIN(TestLayerStage)
#include "tst_ui_layerstage.moc"
