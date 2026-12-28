/**
 * @file tst_engine_host.cpp
 * @brief The native window that holds a page on Windows stays where its widget is. Needs no engine and no page.
 */
#ifdef _WIN32
#include "engine/webview2/WebView2Host.h"
#endif

#include <QTest>
#include <QWidget>

class TestHost : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void movesWithTheWidgetsAboveIt();
};

void TestHost::initTestCase()
{
#ifndef Q_OS_WIN
    QSKIP("Only WebView2 needs a native window for a page.");
#endif
}

void TestHost::movesWithTheWidgetsAboveIt()
{
#ifdef Q_OS_WIN
    using hub::webview2::Host;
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

    // Asked of Windows itself: Qt believes that the window has moved.
    const auto place = [&]
    {
        RECT r {};
        GetWindowRect(host.nativeWindow(), &r);
        POINT at { r.left, r.top };
        ScreenToClient(reinterpret_cast<HWND>(window.winId()), &at);
        return QPoint(at.x, at.y);
    };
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

QTEST_MAIN(TestHost)
#include "tst_engine_host.moc"
