/**
 * @file tst_ui_native_page.cpp
 * @brief What stands where a page belongs while one page takes the place of another, for pages that draw in windows of their own, as
 *        Edge's do. Here they are plain widgets that say by order when they have drawn.
 */
#include "ui_preview.h"

#include "platform/NativePage.h"
#include "ui/ThemeHost.h"
#include "ui/window/PageFrame.h"

#include <QTest>

#include <memory>

using namespace hub;

namespace
{

constexpr int PatienceMs = 500;

class Page : public NativePage
{
public:
    explicit Page(const char* name)
    {
        setObjectName(QLatin1StringView(name));
        setFocusPolicy(Qt::StrongFocus);
        setAttribute(Qt::WA_DontCreateNativeAncestors);
        setAttribute(Qt::WA_NativeWindow);
    }
    int hidden = 0;                                         ///< How often it went.

protected:
    void hideEvent(QHideEvent*) override { ++hidden; }
};

/** A window with a place for a page, and that is all. */
struct Place
{
    Place()
    {
        window.resize(400, 300);
        area.setGeometry(20, 30, 300, 200);
        window.show();
    }
    bool lies(const QWidget& upper, const QWidget& lower) const { return area.children().indexOf(&upper) > area.children().indexOf(&lower); }

    preview::Application app;
    QWidget window;
    PageArea area { app, QStringLiteral("Nothing"), &window };
};

/** Shown by somebody, and nobody is kept from using it. */
bool isOpen(const QWidget& page) { return page.isVisible() && page.isEnabled(); }
/** As it was before anybody borrowed it. */
bool isBack(const QWidget& page) { return !page.isVisible() && page.isEnabled() && !page.parentWidget(); }

} // namespace

class TestNativePage : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase() { m_host = std::make_unique<ThemeHost>([] { return 1.0; }); }

    void theOldOneStaysUntilTheNewOneHasDrawn()
    {
        Page one("one"), two("two");
        Place place;
        place.area.showPage(&one);
        QVERIFY(isOpen(one));
        QCOMPARE(place.window.focusWidget(), nullptr);
        one.setFocus();
        emit one.drawn();
        QVERIFY(isOpen(one));

        place.area.showPage(&two);
        QCOMPARE(place.area.page(), &two);
        QVERIFY(isOpen(two));
        QVERIFY(one.isVisible());
        QVERIFY(!one.isEnabled());                          // No click is meant for it.
        QVERIFY(place.lies(one, two));
        QCOMPARE(place.window.focusWidget(), &two);         // Nor a key.
        place.area.resize(310, 210);                        // As when the bar for searching goes.
        QCOMPARE(one.size(), place.area.size());
        QCOMPARE(two.size(), place.area.size());

        emit one.drawn();                                   // Late, and nobody waits for it.
        QVERIFY(one.isVisible());
        emit two.drawn();
        QVERIFY(isBack(one));
        QVERIFY(isOpen(two));
        QCOMPARE(place.window.focusWidget(), &two);
        QCOMPARE(two.hidden, 0);
    }

    void nobodyWaitsForEver()
    {
        Page one("one"), hangs("hangs");
        Place place;
        place.area.showPage(&one);
        place.area.showPage(&hangs);
        QTest::qWait(PatienceMs / 2);
        QVERIFY(one.isVisible());
        QTRY_VERIFY_WITH_TIMEOUT(isBack(one), PatienceMs);
        QVERIFY(isOpen(hangs));
        emit hangs.drawn();
        QVERIFY(isOpen(hangs));
    }

    void manyChangesInARow()
    {
        Page one("one"), two("two"), three("three");
        Place place;
        place.area.showPage(&one);
        place.area.showPage(&two);
        QTest::qWait(PatienceMs * 3 / 5);
        place.area.showPage(&three);                        // The second one was never seen.
        QVERIFY(isBack(two));
        QVERIFY(one.isVisible() && !one.isEnabled());
        QVERIFY(isOpen(three));
        QVERIFY(place.lies(one, three));
        emit two.drawn();
        QTest::qWait(PatienceMs * 3 / 5);
        QVERIFY(one.isVisible());                           // The third one has its own time.
        emit three.drawn();
        QVERIFY(isBack(one));
        QVERIFY(isOpen(three));
    }

    void thereAndBack()
    {
        Page one("one"), two("two");
        Place place;
        place.area.showPage(&one);
        one.setFocus();
        place.area.showPage(&two);
        place.area.showPage(&one);
        QCOMPARE(place.area.page(), &one);
        QVERIFY(isBack(two));
        QVERIFY(isOpen(one));
        QCOMPARE(one.hidden, 0);                            // It was there all the time.
        QCOMPARE(place.window.focusWidget(), &one);
        QTest::qWait(PatienceMs + 200);
        QVERIFY(isOpen(one));
        place.area.showPage(&two);
        QVERIFY(one.isVisible() && !one.isEnabled());
        emit two.drawn();
        QVERIFY(isBack(one));
    }

    void wordsWaitForNobody()
    {
        Page one("one"), two("two");
        Place place;
        place.area.showPage(&one);
        place.area.showPlaceholder({ .title = QStringLiteral("Opening") }, &two);
        QVERIFY(isBack(one));
        QVERIFY(!two.isVisible());
        QVERIFY(place.area.showsState());
        place.area.showPage(&two);
        QVERIFY(isOpen(two));
        QVERIFY(!place.area.showsState());

        place.area.showPage(&one);
        QVERIFY(two.isVisible());
        place.area.showPlaceholder({ .title = QStringLiteral("It didn't load") }, nullptr);
        QVERIFY(isBack(one) && isBack(two));
        place.area.showPage(&one);
        place.area.showPage(&two);
        place.area.showPage(nullptr);
        QVERIFY(isBack(one) && isBack(two));
    }

    /** It falls asleep, its process dies, or the dock takes it. */
    void theOldOneGoesItsOwnWay()
    {
        auto one = std::make_unique<Page>("one");
        Page two("two"), three("three");
        Place place;
        Place dock;
        place.area.showPage(one.get());
        place.area.showPage(&two);
        one.reset();
        QVERIFY(isOpen(two));
        emit two.drawn();
        QVERIFY(isOpen(two));

        place.area.showPage(&three);
        two.setParent(nullptr);                             // What the app does with one that it closes.
        emit three.drawn();
        QVERIFY(!two.isVisible());
        QVERIFY(isOpen(three));

        place.area.showPage(&two);
        QVERIFY(isOpen(two));
        dock.area.showPage(&three);
        QVERIFY(isOpen(three));
        emit two.drawn();
        QTest::qWait(PatienceMs + 200);
        QVERIFY(isOpen(three));
        QCOMPARE(three.parentWidget(), &dock.area);
        QVERIFY(isOpen(two));
    }

    /** The app takes a page out of the window by itself when it closes it, and the page goes only after the next one has come. */
    void oneThatWasTakenGoesLater_data()
    {
        QTest::addColumn<bool>("native");
        QTest::newRow("native") << true;
        QTest::newRow("ordinary") << false;
    }
    void oneThatWasTakenGoesLater()
    {
        QFETCH(const bool, native);
        std::unique_ptr<QWidget> one(native ? new Page("one") : new QWidget);
        Place place;
        const std::unique_ptr<QWidget> two(native ? new Page("two") : new QWidget);
        place.area.showPage(one.get());
        one->setParent(nullptr);
        place.area.showPage(two.get());
        one.reset();
        const bool isKept = place.area.page() == two.get();
        const bool hasWords = place.area.showsState();
        two->setParent(nullptr);
        QVERIFY(isKept);
        QVERIFY(!hasWords);
    }

    void theOldOneComesBackFromElsewhere()
    {
        Page one("one"), two("two");
        Place place;
        Place dock;
        place.area.showPage(&one);
        place.area.showPage(&two);
        dock.area.showPage(&one);
        place.area.showPage(&one);
        QTest::qWait(PatienceMs + 200);
        QCOMPARE(place.area.page(), &one);
        QVERIFY(isOpen(one));
    }

    void theNewOneGoesFirst()
    {
        Page one("one");
        auto two = std::make_unique<Page>("two");
        Place place;
        place.area.showPage(&one);
        place.area.showPage(two.get());
        two.reset();
        QVERIFY(isBack(one));
        QVERIFY(place.area.showsState());
    }

    void onlyWhereSomebodyLooks()
    {
        Page one("one"), two("two");
        Place place;
        place.area.showPage(&one);
        place.window.hide();
        place.area.showPage(&two);
        QVERIFY(isBack(one));
        place.window.show();
        QVERIFY(isOpen(two));
        place.area.showPage(&one);
        place.window.hide();                                // In the middle of it: then the new one never draws.
        QTRY_VERIFY_WITH_TIMEOUT(isBack(two), PatienceMs * 2);
        place.window.show();
        QVERIFY(isOpen(one));
    }

    /** Both pages belong to somebody else, also when the window goes in the middle of a change. */
    void theWindowGoes()
    {
        Page one("one"), two("two");
        {
            Place place;
            place.area.showPage(&one);
            place.area.showPage(&two);
        }
        QVERIFY(isBack(one) && isBack(two));
    }

    /** A page that is painted into the window itself is there at once. */
    void anOrdinaryPageWaitsForNothing()
    {
        QWidget one, two;
        Page native("native");
        Place place;
        place.area.showPage(&one);
        place.area.showPage(&two);
        QVERIFY(!one.isVisible());
        QVERIFY(isOpen(two));
        place.area.showPage(&native);
        QVERIFY(!two.isVisible());
        QVERIFY(isOpen(native));
        place.area.showPage(&one);
        QVERIFY(isBack(native));
        QVERIFY(isOpen(one));
        place.area.showPage(nullptr);
    }

private:
    std::unique_ptr<ThemeHost> m_host;
};

QTEST_MAIN(TestNativePage)
#include "tst_ui_native_page.moc"
