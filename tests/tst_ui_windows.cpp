/**
 * @file tst_ui_windows.cpp
 * @brief The dock on Windows: programs in full screen, a new taskbar, and the place on top. Needs a real desktop (or Wine's).
 *
 * The program in full screen is this one, started again with --film. What the taskbar would say about it is said by the test.
 */
#include <QApplication>
#include <QTest>

#ifdef Q_OS_WIN

#include "Helper.h"
#include "platform/dock/DockStage.h"
#include "platform/dock/WindowsDesktop.h"

#include <QDialog>
#include <QProcess>
#include <QScreen>
#include <QSignalSpy>
#include <QWidget>

#include <shellapi.h>

#include <cstdio>
#include <memory>

using namespace hub;
using namespace Qt::StringLiterals;

namespace
{

constexpr UINT AppBarMessage = WM_APP + 1;

HWND handleOf(const QWidget& window) { return reinterpret_cast<HWND>(window.winId()); }
bool isOnTop(const QWidget& window) { return GetWindowLongPtrW(handleOf(window), GWL_EXSTYLE) & WS_EX_TOPMOST; }
void takeFromTop(const QWidget& window) { SetWindowPos(handleOf(window), HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE); }
bool isAbove(const QWidget& upper, const QWidget& lower) { return WindowsDesktop::isInOrder({ handleOf(lower), handleOf(upper) }); }
void putAbove(const QWidget& window) { WindowsDesktop::putOnTop(handleOf(window)); }
void taskbarSays(HWND to, bool film) { SendMessageW(to, AppBarMessage, ABN_FULLSCREENAPP, film); }

/** Another program with a window in front, until it is destroyed. */
class Film
{
public:
    explicit Film(const QString& kind)
    {
        startSelf(m_program, { kind });
        m_isThere = m_program.waitForReadyRead(20000)
            && QTest::qWaitFor([this]
            {
                DWORD process = 0;
                m_window = GetForegroundWindow();
                GetWindowThreadProcessId(m_window, &process);
                return process == m_program.processId();
            });
    }
    ~Film()
    {
        m_program.kill();
        m_program.waitForFinished();
    }
    bool isThere() const { return m_isThere; }
    HWND window() const { return m_window; }

private:
    HWND m_window = nullptr;
    QProcess m_program;
    bool m_isThere = false;
};

int showFilm(int argc, char** argv, bool full)
{
    QApplication app(argc, argv);
    QWidget window(nullptr, Qt::FramelessWindowHint);
    const QRect screen = QGuiApplication::primaryScreen()->geometry();
    window.setGeometry(full ? screen : screen.adjusted(0, 0, 0, -60));
    window.show();
    window.activateWindow();
    QObject::connect(&app, &QGuiApplication::focusWindowChanged, &app, [] { std::puts("there"); std::fflush(stdout); });
    return QApplication::exec();
}

} // namespace

class TestWindows : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        if (QGuiApplication::platformName() != "windows"_L1) { QSKIP("Needs the desktop."); }
    }

    void aFilmCoversItsScreen()
    {
        WindowsDesktop desktop;
        QVERIFY(desktop.window());
        QVERIFY(!IsWindowVisible(desktop.window()));
        const QScreen& screen = *QGuiApplication::primaryScreen();
        QSignalSpy changed(&desktop, &WindowsDesktop::changed);
        {
            const Film film(u"--film"_s);
            QVERIFY(film.isThere());
            QVERIFY(!desktop.isCovered(screen));            // Only when the taskbar has said so: a maximised window looks the same.
            taskbarSays(desktop.window(), true);
            QCOMPARE(changed.count(), 1);
            QVERIFY(desktop.isCovered(screen));
            taskbarSays(desktop.window(), true);
            QCOMPARE(changed.count(), 1);

            QWidget own;                                    // The user works in another window, and the film is still there.
            own.show();
            own.activateWindow();
            QVERIFY(QTest::qWaitForWindowActive(&own));
            QVERIFY(desktop.isCovered(screen));
        }
        QVERIFY(!desktop.isCovered(screen));
        taskbarSays(desktop.window(), false);
        QCOMPARE(changed.count(), 2);
    }

    void aSmallerWindowCoversNothing()
    {
        WindowsDesktop desktop;
        const Film film(u"--no-film"_s);                    // On another screen, for instance.
        QVERIFY(film.isThere());
        taskbarSays(desktop.window(), true);
        QVERIFY(!desktop.isCovered(*QGuiApplication::primaryScreen()));
    }

    void aNewTaskbarIsHeard()
    {
        WindowsDesktop desktop;
        taskbarSays(desktop.window(), true);
        QSignalSpy created(&desktop, &WindowsDesktop::taskbarCreated);
        QSignalSpy changed(&desktop, &WindowsDesktop::changed);
        SendMessageW(desktop.window(), RegisterWindowMessageW(L"TaskbarCreated"), 0, 0);
        QCOMPARE(created.count(), 1);
        QCOMPARE(changed.count(), 1);                       // What was in full screen is not known any more.
    }

    void theDockStaysOnTopWithoutAFight()
    {
        ScreenWatch screens;
        QString problem;
        const std::unique_ptr<DockStage> stage = DockStage::create(screens, &problem);
        QVERIFY2(stage, qPrintable(problem));
        QVERIFY(DockStage::platformForDock().isEmpty());
        QWidget page;
        DockStage::dress(page, true);
        QWidget other;
        other.show();
        other.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&other));

        const DockStage::Piece piece { .window = &page, .spot = { {}, DockCorner::BottomRight }, .size = { 300, 200 }, .inset = { 10, 20 }, .takesKeys = true };
        stage->arrange({ piece });
        QVERIFY(page.isVisible());
        QVERIFY(isOnTop(page));
        const QRect area = QGuiApplication::primaryScreen()->availableGeometry();
        QCOMPARE(page.windowHandle()->geometry(), QRect(QPoint(area.right() - 309, area.bottom() - 219), QSize(300, 200)));
        QTest::qWait(100);
        QVERIFY(other.isActiveWindow());                    // Opening leaves the keyboard where it is.

        takeFromTop(page);
        QTest::qWait(300);
        QVERIFY(!isOnTop(page));                            // Nobody watches it all the time,
        stage->arrange({ piece });
        QVERIFY(isOnTop(page));                             // but it is looked at whenever the dock is placed.
        QVERIFY(!WindowsDesktop::keepOnTop(handleOf(page)));

        const HWND listener = FindWindowExW(nullptr, nullptr, L"CommsHubDesktop", nullptr);
        QVERIFY(listener);
        QDialog question(&page);                            // It goes and comes with the page, and nobody has answered it meanwhile.
        question.resize(100, 60);
        question.open();
        QVERIFY(QTest::qWaitForWindowExposed(&question));
        const auto isShown = [&] { return IsWindowVisible(handleOf(question)) != 0; };
        {
            const Film film(u"--film"_s);
            QVERIFY(film.isThere());
            taskbarSays(listener, true);
            QVERIFY(!page.isVisible() && !isShown());
            stage->arrange({ piece });
            QVERIFY(!page.isVisible() && !isShown());
            QVERIFY(question.isVisible());
            stage->call();
            QVERIFY(page.isVisible() && isShown());
        }
        taskbarSays(listener, false);
        QVERIFY(page.isVisible());
        stage->arrange({});
        QVERIFY(!page.isVisible());
    }

    /** Below the edge a question looks as if it were not there, and the page waits for its answer. */
    void aQuestionIsAboveTheDock()
    {
        ScreenWatch screens;
        const std::unique_ptr<DockStage> stage = DockStage::create(screens, nullptr);
        QVERIFY(stage);
        QWidget edge;
        QWidget page;
        QWidget strip;
        DockStage::dress(edge, false);
        edge.setWindowFlag(Qt::WindowTransparentForInput);
        DockStage::dress(page, true);
        DockStage::dress(strip, false);
        const auto pieceOf = [](QWidget& window, const QSize& size, int x)
        {
            return DockStage::Piece { .window = &window, .spot = { {}, DockCorner::BottomLeft }, .size = size, .inset = { x, 20 }, .takesKeys = false };
        };
        QList<DockStage::Piece> all { pieceOf(edge, { 400, 300 }, 60), pieceOf(page, { 400, 300 }, 60), pieceOf(strip, { 60, 300 }, 0) };
        all[1].takesKeys = true;
        stage->arrange(all);
        QVERIFY(isAbove(page, edge) && isOnTop(strip));

        // One that is there already, and the page asks once more, as after a wrong password.
        QDialog first(&page);
        QDialog second(&page);
        edge.setObjectName(u"edge"_s);
        page.setObjectName(u"page"_s);
        strip.setObjectName(u"strip"_s);
        first.setObjectName(u"first question"_s);
        second.setObjectName(u"second question"_s);
        for (QDialog* const question : { &first, &second })
        {
            question->setWindowModality(Qt::WindowModal);
            question->resize(200, 100);
            question->show();
            question->raise();
            QVERIFY(isOnTop(*question));
            QVERIFY(QTest::qWaitForWindowExposed(question));
            QTRY_VERIFY(isAbove(page, edge) && isAbove(first, page) && isAbove(*question, page));
            QVERIFY(isOnTop(strip));
        }

        const auto isRight = [&] { return isAbove(page, edge) && isAbove(first, page) && isAbove(second, page) && isOnTop(strip); };
        for (const QWidget* const one : { &edge, &page, &strip, static_cast<QWidget*>(&first), static_cast<QWidget*>(&second) })
        {
            takeFromTop(*one);                              // Windows or another program did it.
            QVERIFY(!isRight());
            stage->arrange(all);
            QVERIFY2(isRight(), qPrintable(one->objectName()));
        }
        putAbove(edge);                                     // All of them stay on top, and still nobody would see the question.
        QVERIFY(!isRight());
        stage->standBack(true);                             // For the file chooser. It would get below the page.
        stage->arrange(all);
        QVERIFY(!isRight());
        stage->standBack(false);
        QVERIFY(isRight());
        putAbove(first);                                    // The user may put one question in front of the other,
        putAbove(strip);                                    // and where the strip stands does not matter: nothing to do.
        stage->arrange(all);
        QVERIFY(isAbove(strip, first) && isAbove(first, second));
    }

    /** The keyboard is in a window of Edge inside the page then, and Qt does not hear that it leaves. */
    void leavingAPageEndsTheCall()
    {
        ScreenWatch screens;
        const std::unique_ptr<DockStage> stage = DockStage::create(screens, nullptr);
        QVERIFY(stage);
        QWidget page;
        DockStage::dress(page, true);
        QWidget host(&page);                                // As the page's view has one.
        host.setAttribute(Qt::WA_NativeWindow);
        stage->arrange({ { .window = &page, .spot = { {}, DockCorner::BottomRight }, .size = { 300, 200 }, .inset = { 10, 20 }, .takesKeys = true } });
        const HWND inside = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE, 0, 0, 50, 50, handleOf(host), nullptr, nullptr, nullptr);
        QVERIFY(inside);
        const Film film(u"--film"_s);
        QVERIFY(film.isThere());
        taskbarSays(FindWindowExW(nullptr, nullptr, L"CommsHubDesktop", nullptr), true);
        QVERIFY(!page.isVisible());
        QTest::qWait(200);                                  // What Qt still has to say about the film's arrival is not about later.
        stage->call();
        if (!QTest::qWaitFor([&] { return GetForegroundWindow() == handleOf(page); }, 2000)) { QSKIP("Windows does not let the test come forward."); }
        SetFocus(inside);
        QTest::qWait(200);
        QCOMPARE(QGuiApplication::focusWindow(), host.windowHandle());
        QVERIFY(page.isVisible());
        SetForegroundWindow(film.window());
        QTRY_VERIFY(!page.isVisible());
    }
};

int main(int argc, char** argv)
{
    if (argc == 2 && qstrcmp(argv[1], "--film") == 0) { return showFilm(argc, argv, true); }
    if (argc == 2 && qstrcmp(argv[1], "--no-film") == 0) { return showFilm(argc, argv, false); }
    QApplication app(argc, argv);
    TestWindows test;
    return QTest::qExec(&test, argc, argv);
}

#else

class TestWindows : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase() { QSKIP("Needs Windows."); }
};

QTEST_MAIN(TestWindows)

#endif

#include "tst_ui_windows.moc"
