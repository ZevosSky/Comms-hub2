/**
 * @file tst_engine_gate.cpp
 * @brief OpeningGate: while one canvas is on its way to its first picture, no other one draws. Without the engine and without a page.
 *
 * tests/lab/freeze_lab.py shows with the real engine what this is good for.
 */
#include <QTest>

#if __has_include(<QWebEngineView>)
#include "engine/qtwebengine/OpeningGate.h"

#include <QElapsedTimer>
#include <QQuickItem>
#include <QQuickWidget>
#include <QWidget>

#include <array>
#include <memory>

using namespace hub;

namespace
{

constexpr int WaitMs = 5000;
constexpr int SomeMs = 200;                                 ///< Forty times as long as Qt needs to draw.

/** What the engine has in a canvas: something that is told of a new picture by a queued call, and is asked for it when Qt draws. */
class Item final : public QQuickItem
{
public:
    explicit Item(QQuickItem* parent) : QQuickItem(parent) { setFlag(ItemHasContents); }

    void handOver() { QMetaObject::invokeMethod(this, &QQuickItem::update, Qt::QueuedConnection); }

    int taken = 0;

protected:
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData*) override
    {
        ++taken;
        return old;
    }
};

class Canvas final : public QQuickWidget
{
public:
    explicit Canvas(QWidget& window, int place) : QQuickWidget(&window)
    {
        setResizeMode(SizeRootObjectToView);
        auto* const root = new QQuickItem;
        item = new Item(root);
        setContent({}, nullptr, root);
        setGeometry(place * 100, 0, 100, 100);
    }

    /** Shown, and with its first picture on the screen. */
    void open()
    {
        show();
        item->handOver();
        QTRY_VERIFY_WITH_TIMEOUT(item->taken > 0, WaitMs);
        QTest::qWait(SomeMs);
        item->taken = 0;
    }

    Item* item = nullptr;
    int shown = 0;
    int scaled = 0;

protected:
    bool event(QEvent* event) override
    {
        if (event->type() == QEvent::DevicePixelRatioChange) { ++scaled; }
        return QQuickWidget::event(event);
    }
    void showEvent(QShowEvent* event) override
    {
        ++shown;
        QQuickWidget::showEvent(event);
    }
};

} // namespace
#endif

class TestEngineGate : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
#if !__has_include(<QWebEngineView>)
        QSKIP("only with Qt WebEngine");
#endif
    }

#if __has_include(<QWebEngineView>)
    void init()
    {
        m_window = std::make_unique<QWidget>();
        m_window->resize(400, 200);
        m_window->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_window.get()));
    }
    void cleanup() { m_window.reset(); }

    void holdsTheOthersUntilTheFirstPicture()
    {
        const OpeningGate gate;
        Canvas film(*m_window, 0);
        film.open();
        Canvas opened(*m_window, 1);
        opened.show();
        QVERIFY(OpeningGate::holds(film));
        QVERIFY(!OpeningGate::holds(opened));
        film.item->handOver();
        QTest::qWait(SomeMs);
        QCOMPARE(film.item->taken, 0);

        // Nobody has to tell the film again.
        opened.item->handOver();
        QTRY_COMPARE_WITH_TIMEOUT(film.item->taken, 1, WaitMs);
        QVERIFY(!OpeningGate::holds(film));
        film.item->handOver();
        QTRY_COMPARE_WITH_TIMEOUT(film.item->taken, 2, WaitMs);
    }

    /** Qt draws a canvas at once when it is shown or gets another size. */
    void tellsTheSizeAndTheShowingLater()
    {
        const OpeningGate gate;
        Canvas film(*m_window, 0);
        film.open();
        Canvas other(*m_window, 1);
        other.open();
        other.hide();
        Canvas opened(*m_window, 2);
        opened.show();
        film.item->handOver();
        other.item->handOver();
        QCoreApplication::sendPostedEvents();
        film.resize(90, 80);
        film.resize(80, 90);
        other.show();
        QTest::qWait(SomeMs);
        QCOMPARE(film.item->taken, 0);
        QCOMPARE(other.item->taken, 0);
        QCOMPARE(other.shown, 1);

        opened.item->handOver();
        QTRY_VERIFY_WITH_TIMEOUT(film.item->taken > 0 && other.item->taken > 0, WaitMs);
        QTRY_COMPARE_WITH_TIMEOUT(film.rootObject()->size(), QSizeF(80, 90), WaitMs);
        QCOMPARE(other.shown, 2);
    }

    /** The window has come to a screen with another scale. */
    void tellsTheScaleLater()
    {
        const OpeningGate gate;
        Canvas film(*m_window, 0);
        film.open();
        Canvas opened(*m_window, 1);
        opened.show();
        film.item->handOver();
        QCoreApplication::sendPostedEvents();
        QEvent scale(QEvent::DevicePixelRatioChange);
        QCoreApplication::sendEvent(&film, &scale);
        QCOMPARE(film.item->taken, 0);
        QCOMPARE(film.scaled, 0);

        opened.item->handOver();
        QTRY_COMPARE_WITH_TIMEOUT(film.scaled, 1, WaitMs);
        QTRY_COMPARE_WITH_TIMEOUT(film.item->taken, 1, WaitMs);
    }

    /** What has had its picture gets no other first one, so nobody has to wait when it is shown again. */
    void knowsWhoHasHadAPicture()
    {
        const OpeningGate gate;
        Canvas film(*m_window, 0);
        film.open();
        Canvas other(*m_window, 1);
        other.open();
        other.hide();
        other.show();
        QVERIFY(!OpeningGate::holds(film));
    }

    void waitsForNobodyForLong()
    {
        const OpeningGate gate;
        Canvas film(*m_window, 0);
        film.open();
        Canvas mute(*m_window, 1);
        QElapsedTimer since;
        since.start();
        mute.show();
        film.item->handOver();
        QTRY_COMPARE_WITH_TIMEOUT(film.item->taken, 1, 3 * WaitMs);
        QCOMPARE_GE(since.elapsed(), 4900);
        QCOMPARE_LT(since.elapsed(), 7000);

        // It comes all the same. From then on it is like the others.
        mute.item->handOver();
        QTest::qWait(SomeMs);
        mute.hide();
        mute.show();
        QVERIFY(!OpeningGate::holds(film));
    }

    /** Its page has gone before the first picture, as in a window that closes at once. The engine may still enter it, but no picture comes. */
    void waitsOnlyBrieflyForWhatIsHidden()
    {
        const OpeningGate gate;
        Canvas film(*m_window, 0);
        film.open();
        Canvas leaving(*m_window, 1);
        leaving.show();
        QElapsedTimer since;
        since.start();
        leaving.hide();
        film.item->handOver();
        QTRY_COMPARE_WITH_TIMEOUT(film.item->taken, 1, WaitMs);
        QCOMPARE_GE(since.elapsed(), 250);
        QCOMPARE_LT(since.elapsed(), 2000);

        // It was only another app's turn. Now the picture can be awaited again.
        leaving.show();
        QTest::qWait(600);
        QVERIFY(OpeningGate::holds(film));
    }

    void doesNotWaitForWhatIsGone()
    {
        const OpeningGate gate;
        Canvas film(*m_window, 0);
        film.open();
        auto opened = std::make_unique<Canvas>(*m_window, 1);
        opened->show();
        QVERIFY(OpeningGate::holds(film));
        opened.reset();
        QVERIFY(!OpeningGate::holds(film));
    }

    /** Else each would wait for the other, as long as the limit allows. */
    void opensSeveralAtOnce()
    {
        const OpeningGate gate;
        std::array<std::unique_ptr<Canvas>, 3> all;
        for (int place = 0; place < 3; ++place)
        {
            all[std::size_t(place)] = std::make_unique<Canvas>(*m_window, place);
            all[std::size_t(place)]->show();
        }
        QVERIFY(OpeningGate::holds(*all[0]));
        for (const auto& one : all) { one->item->handOver(); }
        QElapsedTimer since;
        since.start();
        for (const auto& one : all) { QTRY_VERIFY_WITH_TIMEOUT(one->item->taken > 0, WaitMs); }
        QCOMPARE_LT(since.elapsed(), 800);
    }

private:
    std::unique_ptr<QWidget> m_window;
#endif
};

QTEST_MAIN(TestEngineGate)
#include "tst_engine_gate.moc"
