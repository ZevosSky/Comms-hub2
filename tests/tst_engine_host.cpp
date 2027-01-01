/**
 * @file tst_engine_host.cpp
 * @brief The native window that holds a page on Windows stays where its widget is. Needs no engine and no page.
 */
#ifdef _WIN32
#include "engine/webview2/WebView2Host.h"
#endif
#include "platform/FirstGround.h"

#include <QAbstractNativeEventFilter>
#include <QTest>
#include <QWidget>

#include <algorithm>

class TestHost : public QObject
{
    Q_OBJECT

public:
    static void initMain() { QCoreApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings); } // As the engine does.

private slots:
    void initTestCase();
    void movesWithTheWidgetsAboveIt();
    void aHiddenPageKeepsItsPlace();
    void goesBackToItsPlace();
    void goesBackWhenLeftAlone();
    void givesInToWhoInsists();
    void aClickPassesByADisabledPage();
    void theGroundReachesBelowAPage();
    void theGroundIsThereEachTime();
};

#ifdef Q_OS_WIN
namespace
{

using hub::webview2::Host;

/** Where the page lies in its window. Asked of Windows itself: Qt believes that it is where it should be, or the other way round. */
QRect placeOf(const Host& page)
{
    RECT r {};
    GetWindowRect(page.nativeWindow(), &r);
    POINT at { r.left, r.top };
    ScreenToClient(reinterpret_cast<HWND>(page.window()->winId()), &at);
    return QRect(at.x, at.y, r.right - r.left, r.bottom - r.top);
}

} // namespace
#endif

void TestHost::initTestCase()
{
#ifndef Q_OS_WIN
    QSKIP("Only WebView2 needs a native window for a page.");
#endif
}

void TestHost::movesWithTheWidgetsAboveIt()
{
#ifdef Q_OS_WIN
    QWidget window;
    window.resize(600, 400);
    QWidget row(&window); // As the row of the main window that moves down when a message appears above it.
    row.setGeometry(0, 0, 500, 300);
    QWidget stack(&row);
    stack.setGeometry(50, 0, 400, 300);
    Host host(Host::Kind::Embedded);
    host.setParent(&stack);
    host.setGeometry(0, 0, 400, 300);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    const auto place = [&] { return placeOf(host).topLeft(); };
    const auto expected = [&](int x, int y) { return (QPointF(x, y) * window.devicePixelRatioF()).toPoint(); };
    QTRY_COMPARE(place(), expected(50, 0));

    row.move(0, 40);
    QTRY_COMPARE(place(), expected(50, 40));
    stack.move(80, 10);
    QTRY_COMPARE(place(), expected(80, 50));

    host.hide();
    row.move(0, 0);
    host.show();
    QTRY_COMPARE(place(), expected(80, 10));

    // A widget that is no longer above it moves without it.
    host.setParent(&window);
    host.move(5, 5);
    host.show();
    QTRY_COMPARE(place(), expected(5, 5));
    stack.move(0, 0);
    row.move(20, 20);
    QTest::qWait(50);
    QCOMPARE(place(), expected(5, 5));
#endif
}

#ifdef Q_OS_WIN
namespace
{

/** A window with a page in a frame, as the main window and the dock are. */
class Window : public QWidget
{
public:
    QWidget area { this };

    void hold(Host& page)
    {
        page.setParent(&area);
        page.setGeometry(area.rect());
    }

    QRect place() const                                     ///< Where a page belongs, in pixels of the screen.
    {
        const double scale = devicePixelRatioF();
        return QRect((QPointF(area.pos()) * scale).toPoint(), (QSizeF(area.size()) * scale).toSize());
    }

protected:
    void resizeEvent(QResizeEvent*) override
    {
        area.setGeometry(rect().adjusted(10, 40, -10, -10));
        for (Host* page : area.findChildren<Host*>()) { page->setGeometry(area.rect()); }
    }
};

/** Counts how often somebody wants another place for a window, and lets it be no wider than `most`. */
class Stubborn : public QAbstractNativeEventFilter
{
public:
    Stubborn(HWND window, int most) : m_window(window), m_most(most) { qApp->installNativeEventFilter(this); }
    int asked = 0;

    bool nativeEventFilter(const QByteArray&, void* message, qintptr*) override
    {
        const MSG& one = *static_cast<const MSG*>(message);
        if (one.hwnd != m_window || one.message != WM_WINDOWPOSCHANGING) { return false; }
        auto& place = *reinterpret_cast<WINDOWPOS*>(one.lParam);
        ++asked;
        if (!(place.flags & SWP_NOSIZE)) { place.cx = std::min(place.cx, m_most); }
        return false;
    }

private:
    HWND m_window;
    int m_most;
};

} // namespace
#endif

/**
 * An app that still opens in the main window goes on to the dock with it. Qt makes the dock's window at a first size of its own, and the
 * page's with it. What Windows has to say about that is read when the dock has its real size already and the page is still hidden.
 */
void TestHost::aHiddenPageKeepsItsPlace()
{
#ifdef Q_OS_WIN
    Window before;
    Window dock;
    Host page(Host::Kind::Embedded);                        // The last one, so that no window destroys it.
    before.resize(600, 400);
    before.hold(page);
    page.hide();
    before.show();
    QVERIFY(QTest::qWaitForWindowExposed(&before));
    QVERIFY(page.nativeWindow());
    page.setParent(nullptr);

    dock.resize(400, 300);
    dock.area.setGeometry(10, 40, 380, 250);                // A hidden window tells it only when it is shown.
    dock.hold(page);
    dock.winId();
    dock.resize(700, 500);
    dock.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dock));
    QTest::qWait(50);
    QVERIFY(!page.isVisible());
    QCOMPARE(page.geometry(), dock.area.rect());
    page.show();
    QTRY_COMPARE(placeOf(page), dock.place());
    QCOMPARE(page.geometry(), dock.area.rect());
#endif
}

void TestHost::goesBackToItsPlace()
{
#ifdef Q_OS_WIN
    Window window;
    Window next;
    Host page(Host::Kind::Embedded);
    window.hold(page);
    window.resize(600, 400);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QTRY_COMPARE(placeOf(page), window.place());

    MoveWindow(page.nativeWindow(), 0, 0, 100, 100, TRUE);
    QTRY_COMPARE(placeOf(page), window.place());
    QCOMPARE(page.geometry(), window.area.rect());

    // What was said about the last window counts for nothing in the next one.
    next.resize(500, 450);
    next.show();
    QVERIFY(QTest::qWaitForWindowExposed(&next));
    MoveWindow(page.nativeWindow(), 0, 0, 100, 100, TRUE);
    next.hold(page);
    page.show();
    QTest::qWait(50);
    QCOMPARE(placeOf(page), next.place());
    QCOMPARE(page.geometry(), next.area.rect());

    next.showMinimized();
    QTest::qWait(50);
    next.showNormal();
    QTRY_COMPARE(placeOf(page), next.place());
    QCOMPARE(page.geometry(), next.area.rect());
#endif
}

/** Whoever moves it a few times and then no more does not insist. */
void TestHost::goesBackWhenLeftAlone()
{
#ifdef Q_OS_WIN
    Window window;
    Host page(Host::Kind::Embedded);
    window.hold(page);
    window.resize(600, 400);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QTRY_COMPARE(placeOf(page), window.place());
    for (int i = 0; i < 3; ++i)
    {
        MoveWindow(page.nativeWindow(), 0, 0, 100 + i, 100, TRUE);
        QTest::qWait(100);
    }
    QTRY_COMPARE(placeOf(page), window.place());
    QCOMPARE(page.geometry(), window.area.rect());
#endif
}

/** Two that both want to have the last word would pull at the page for ever. */
void TestHost::givesInToWhoInsists()
{
#ifdef Q_OS_WIN
    Window window;
    Host page(Host::Kind::Embedded);
    window.hold(page);
    window.resize(600, 400);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QTRY_COMPARE(placeOf(page), window.place());
    int moved = 0;
    const auto rival = connect(&page, &Host::positionChanged, &page, [&]
    {
        QMetaObject::invokeMethod(&page, [&] { ++moved; MoveWindow(page.nativeWindow(), 0, 0, 100 + moved, 100, TRUE); }, Qt::QueuedConnection);
    });
    MoveWindow(page.nativeWindow(), 0, 0, 100, 100, TRUE);
    QTest::qWait(400);
    QVERIFY2(moved < 10, qPrintable(QStringLiteral("It went back and forth %1 times").arg(moved)));
    QTest::qWait(2500);                                     // It tries once more when it was left alone for a while, and no third time.
    const int movedByThen = moved;
    QTest::qWait(1500);
    QCOMPARE(moved, movedByThen);
    QVERIFY2(moved < 10, qPrintable(QStringLiteral("It went back and forth %1 times").arg(moved)));
    disconnect(rival);
    window.resize(640, 480);                                // Another size is another matter.
    QTRY_COMPARE(placeOf(page), window.place());
    QCOMPARE(page.geometry(), window.area.rect());
    QTest::qWait(1100);                                     // As is what somebody does later.
    MoveWindow(page.nativeWindow(), 0, 0, 100, 100, TRUE);
    QTRY_COMPARE_WITH_TIMEOUT(placeOf(page), window.place(), 500);

    Stubborn stubborn(page.nativeWindow(), 300);
    window.resize(700, 480);
    QTest::qWait(3500);
    QCOMPARE(placeOf(page).width(), 300);
    QVERIFY2(stubborn.asked < 10, qPrintable(QStringLiteral("It was asked %1 times").arg(stubborn.asked)));
#endif
}

/** A page that gives way lies over the next one until that has drawn. Whoever clicks there means the next one. */
void TestHost::aClickPassesByADisabledPage()
{
#ifdef Q_OS_WIN
    Window window;
    Host before(Host::Kind::Embedded);
    Host next(Host::Kind::Embedded);
    window.setWindowFlag(Qt::WindowStaysOnTopHint);
    window.hold(before);
    window.hold(next);
    window.resize(600, 400);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QTRY_COMPARE(placeOf(next), window.place());
    RECT r {};
    GetWindowRect(before.nativeWindow(), &r);
    const auto hit = [middle = POINT { (r.left + r.right) / 2, (r.top + r.bottom) / 2 }] { return WindowFromPoint(middle); };
    QCOMPARE(hit(), next.nativeWindow());                   // The last one that came is on top.
    next.lower();
    QCOMPARE(hit(), before.nativeWindow());
    before.setEnabled(false);
    QVERIFY(IsWindowVisible(before.nativeWindow()));
    QCOMPARE(hit(), next.nativeWindow());
    before.setEnabled(true);
    QCOMPARE(hit(), before.nativeWindow());
#endif
}

#ifdef Q_OS_WIN
namespace
{

/** Has a colour from the start, and a page that draws nothing. */
class Grounded : public Window
{
public:
    Host page { Host::Kind::Embedded };

    Grounded()
    {
        hold(page);
        resize(600, 400);
        // As Edge's own windows, which fill the page and are not asked to paint.
        WNDCLASSW kind {};
        kind.lpfnWndProc = DefWindowProcW;
        kind.hInstance = GetModuleHandleW(nullptr);
        kind.lpszClassName = L"Draws nothing";
        RegisterClassW(&kind);
        page.winId();
        CreateWindowExW(0, kind.lpszClassName, L"", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS, 0, 0, 4000, 4000, page.nativeWindow(), nullptr,
                        kind.hInstance, nullptr);
    }

    /** What the window itself has at a point, also below the page. */
    QColor below(QPoint at) const
    {
        const HWND window = reinterpret_cast<HWND>(internalWinId());
        const HDC from = GetDCEx(window, nullptr, DCX_CACHE);
        const COLORREF colour = GetPixel(from, at.x(), at.y());
        ReleaseDC(window, from);
        return { GetRValue(colour), GetGValue(colour), GetBValue(colour) };
    }

private:
    bool nativeEvent(const QByteArray& type, void* message, qintptr* result) override
    {
        return m_ground->nativeEvent(message, result) || Window::nativeEvent(type, message, result);
    }

    hub::FirstGround* const m_ground = new hub::FirstGround(this, [] { return QColor(200, 150, 100); });
};

} // namespace
#endif

/** What lies there is seen until the page has drawn: at first nothing at all, and later the last notice that stood there. */
void TestHost::theGroundReachesBelowAPage()
{
#ifdef Q_OS_WIN
    Grounded window;
    window.show();
    const QPoint middle = window.place().center();
    const QPoint beside(window.place().left() / 2, middle.y());
    QCOMPARE(window.below(middle), QColor(200, 150, 100));  // No event has been handled yet.
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QTest::qWait(100);
    QCOMPARE(window.below(middle), QColor(200, 150, 100));  // Qt has painted the rest.
    const QColor painted = window.below(beside);
    QVERIFY(painted != QColor(200, 150, 100));

    hub::layGround(window.area, QColor(10, 20, 30));
    QCOMPARE(window.below(middle), QColor(10, 20, 30));
    QCOMPARE(window.below(window.place().topLeft()), QColor(10, 20, 30));
    QCOMPARE(window.below(window.place().bottomRight()), QColor(10, 20, 30));
    QCOMPARE(window.below(beside), painted);
    window.hide();
    hub::layGround(window.area, QColor(90, 90, 90));        // There is nothing to see, and nothing happens.
#endif
}

/** The dock's window goes and comes again each time it is folded, and a start can be a minimised one. */
void TestHost::theGroundIsThereEachTime()
{
#ifdef Q_OS_WIN
    Grounded window;
    const QColor ground(200, 150, 100);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    for (int round = 0; round < 2; ++round)
    {
        QTest::qWait(100);
        window.hide();
        QTest::qWait(100);
        window.show();
        QCOMPARE(window.below(window.place().center()), ground);
    }
    Grounded later;
    later.showMinimized();
    QTest::qWait(200);
    later.showNormal();
    QCOMPARE(later.below(later.place().center()), ground);
#endif
}

QTEST_MAIN(TestHost)
#include "tst_engine_host.moc"
