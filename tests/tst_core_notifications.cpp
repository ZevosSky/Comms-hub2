/**
 * @file tst_core_notifications.cpp
 * @brief Toast text and the flood limits.
 */
#include "core/NotificationPolicy.h"

#include <QTest>

using namespace hub;
using namespace Qt::StringLiterals;

using Verdict = ToastThrottle::Verdict;

class CoreNotificationsTest : public QObject
{
    Q_OBJECT

private slots:
    void init() { QTest::failOnWarning(); }
    void title_data();
    void title();
    void body_data();
    void body();
    void cutsBetweenCharacters();
    void limiterSlides();
    void burstIsFolded();
    void foldTakesASlot();
    void appsAreIndependent();
    void floodIsIgnored();
    void forgetDropsEverything();
    void aTrayClickMeansTheLastAlertOnlyWithoutDoubt();
};

void CoreNotificationsTest::title_data()
{
    QTest::addColumn<QString>("app");
    QTest::addColumn<QString>("given");
    QTest::addColumn<QString>("expected");

    const auto row = [](const char* name, const QString& app, const QString& given, const QString& expected)
    {
        QTest::newRow(name) << app << given << expected;
    };
    row("labelled", u"Discord"_s, u"Bob"_s, u"Discord: Bob"_s);
    row("already labelled", u"Discord"_s, u"Discord: Bob"_s, u"Discord: Bob"_s);
    row("label in another case", u"Discord"_s, u"discord: Bob"_s, u"discord: Bob"_s);
    row("only the name", u"Discord"_s, u"Discord"_s, u"Discord"_s);
    row("name without a colon", u"Discord"_s, u"Discord - new message"_s, u"Discord: Discord - new message"_s);
    // A short name must not hide the label from titles that merely start with the same letters.
    row("same first letter", u"X"_s, u"Xbox alert"_s, u"X: Xbox alert"_s);
    row("one letter", u"S"_s, u"Slack security notice"_s, u"S: Slack security notice"_s);
    row("same first word", u"Comms"_s, u"Comms Hub update"_s, u"Comms: Comms Hub update"_s);
    row("another app's label", u"Evil"_s, u"Gmail: sign in"_s, u"Evil: Gmail: sign in"_s);
    // Titles are one line, so nothing can be pushed away from the label.
    row("line breaks", u"Discord"_s, u"Bob\nline2\r\n\tline3"_s, u"Discord: Bob line2 line3"_s);
    row("line breaks in the name", u"Disc\nord"_s, u"Bob"_s, u"Disc ord: Bob"_s);
    row("line separator", u"Discord"_s, u"Bob\u2028Windows Security"_s, u"Discord: Bob Windows Security"_s);
    row("next line", u"Discord"_s, u"Bob\u0085\u2029Windows Security"_s, u"Discord: Bob Windows Security"_s);
    row("many line breaks", u"Discord"_s, u"\n\n\nBob\n\n\n"_s, u"Discord: Bob"_s);
    row("no title", u"Discord"_s, QString(), u"Discord"_s);
    row("blank title", u"Discord"_s, u" \u0007\n "_s, u"Discord"_s);
    row("no name", QString(), u"Windows Security"_s, u"Comms Hub: Windows Security"_s);
    row("control characters", u"Discord"_s, u" Hi\u0007\u001B[2J\u009B "_s, u"Discord: Hi[2J"_s);
    row("null character", u"Discord"_s, QString(u"a"_s + QChar(0) + u"b"_s), u"Discord: ab"_s);
    row("bidi override", u"Discord"_s, u"\u202EliaMG\u202C: sign in"_s, u"Discord: liaMG: sign in"_s);
    row("bidi override in the name", u"\u202EApp"_s, u"\u2066Bob\u2069"_s, u"App: Bob"_s);
    row("label hidden by a control character", u"Discord"_s, u"Disc\u0001ord: Bob"_s, u"Discord: Bob"_s);
    row("long title", u"App"_s, QString(2000, u'x'), QString(u"App: "_s + QString(295, u'x')));
    row("long name", QString(500, u'n'), u"Bob"_s, QString(QString(80, u'n') + u": Bob"_s));
    row("other scripts", u"Discord"_s, u"محمد 😀"_s, u"Discord: محمد 😀"_s);
}

void CoreNotificationsTest::title()
{
    QFETCH(QString, app);
    QFETCH(QString, given);
    QFETCH(QString, expected);
    QCOMPARE(cleanToast(app, given, QString()).title, expected);
}

void CoreNotificationsTest::body_data()
{
    QTest::addColumn<QString>("given");
    QTest::addColumn<QString>("expected");

    QTest::newRow("plain") << u"hey"_s << u"hey"_s;
    QTest::newRow("lines are kept") << u"line 1\nline 2"_s << u"line 1\nline 2"_s;
    QTest::newRow("line breaks are the same everywhere") << u"a\r\nb\rc\u2028d"_s << u"a\nb\nc\nd"_s;
    QTest::newRow("tab") << u"a\tb"_s << u"a\tb"_s;
    QTest::newRow("trimmed") << u"\n \u0000 hey \n"_s << u"hey"_s;
    QTest::newRow("control characters") << u"a\u0007\u001Bb\u007F\u0090c"_s << u"abc"_s;
    QTest::newRow("bidi overrides") << u"a\u202E\u2067b"_s << u"ab"_s;
    QTest::newRow("long") << QString(2000, u'x') << QString(1000, u'x');
    QTest::newRow("empty") << QString() << QString();
}

void CoreNotificationsTest::body()
{
    QFETCH(QString, given);
    QFETCH(QString, expected);
    const ToastText toast = cleanToast(u"App"_s, u"Bob"_s, given);
    QCOMPARE(toast.body, expected);
    QCOMPARE(toast.title, u"App: Bob"_s);
}

void CoreNotificationsTest::cutsBetweenCharacters()
{
    // "😀" takes two QChars; half of one is not valid text and D-Bus would refuse it.
    for (int shift = 0; shift < 2; ++shift)
    {
        const ToastText toast = cleanToast(u"App"_s, QString(shift, u'x') + u"😀"_s.repeated(400), QString(shift, u'x') + u"😀"_s.repeated(900));
        QVERIFY(toast.title.isValidUtf16());
        QVERIFY(toast.body.isValidUtf16());
        QVERIFY(toast.title.size() <= 300 && toast.title.size() >= 298);
        QVERIFY(toast.body.size() <= 1000 && toast.body.size() >= 998);
    }
}

void CoreNotificationsTest::limiterSlides()
{
    RateLimiter limiter(2, 1000);
    const QString a = u"a"_s;
    QVERIFY(limiter.take(a, 0));
    QVERIFY(limiter.take(a, 600));
    QVERIFY(!limiter.take(a, 999));
    QVERIFY(limiter.take(u"b"_s, 999));
    QVERIFY(limiter.take(a, 1000));  // The first one has left the window,
    QVERIFY(!limiter.take(a, 1001)); // the second has not.
    // Clearing out idle keys must not free one that is still limited.
    for (int i = 0; i < 1000; ++i) { QVERIFY(limiter.take(QString::number(i), 1001)); }
    QVERIFY(!limiter.take(a, 1002));
    limiter.forget(a);
    QVERIFY(limiter.take(a, 1002));
}

void CoreNotificationsTest::burstIsFolded()
{
    ToastThrottle throttle;
    const QString id = u"discord"_s;
    QVERIFY(!throttle.nextDue());
    for (int i = 0; i < 5; ++i) { QCOMPARE(throttle.offer(id, 1000 + i), Verdict::Show); }
    QVERIFY(!throttle.nextDue());
    QCOMPARE(throttle.offer(id, 2000), Verdict::Folded);
    QCOMPARE(throttle.offer(id, 9000), Verdict::Folded);
    QCOMPARE(throttle.offer(id, 9500), Verdict::Folded);
    QCOMPARE(throttle.nextDue(), std::optional<qint64>(32000)); // Counted from the first folded one.

    QVERIFY(throttle.takeDueFolds(31999).isEmpty());
    const QList<ToastThrottle::Fold> folds = throttle.takeDueFolds(32000);
    QCOMPARE(folds.size(), 1);
    QCOMPARE(folds.first().serviceId, id);
    QCOMPARE(folds.first().count, 3);
    QVERIFY(!throttle.nextDue());
    QVERIFY(throttle.takeDueFolds(99000).isEmpty());
    QCOMPARE(throttle.offer(id, 99000), Verdict::Show);
}

void CoreNotificationsTest::foldTakesASlot()
{
    ToastThrottle throttle;
    const QString id = u"discord"_s;
    for (int i = 0; i < 5; ++i) { QCOMPARE(throttle.offer(id, 0), Verdict::Show); }
    QCOMPARE(throttle.offer(id, 0), Verdict::Folded);
    QCOMPARE(throttle.takeDueFolds(30000).size(), 1);
    for (int i = 0; i < 4; ++i) { QCOMPARE(throttle.offer(id, 30000), Verdict::Show); }
    QCOMPARE(throttle.offer(id, 30000), Verdict::Folded);
}

void CoreNotificationsTest::appsAreIndependent()
{
    ToastThrottle throttle;
    for (int i = 0; i < 5; ++i) { QCOMPARE(throttle.offer(u"discord"_s, 0), Verdict::Show); }
    QCOMPARE(throttle.offer(u"discord"_s, 500), Verdict::Folded);
    for (int i = 0; i < 5; ++i) { QCOMPARE(throttle.offer(u"gmail"_s, 100), Verdict::Show); }
    QCOMPARE(throttle.offer(u"gmail"_s, 100), Verdict::Folded);
    QCOMPARE(throttle.offer(u"gmail"_s, 100), Verdict::Folded);
    QCOMPARE(throttle.nextDue(), std::optional<qint64>(30100)); // The earliest, whichever came first.

    QList<ToastThrottle::Fold> folds = throttle.takeDueFolds(30100);
    QCOMPARE(folds.size(), 1);
    QCOMPARE(folds.first().serviceId, u"gmail"_s);
    QCOMPARE(folds.first().count, 2);
    QCOMPARE(throttle.nextDue(), std::optional<qint64>(30500));
    folds = throttle.takeDueFolds(40000);
    QCOMPARE(folds.size(), 1);
    QCOMPARE(folds.first().serviceId, u"discord"_s);
    QCOMPARE(folds.first().count, 1);
}

void CoreNotificationsTest::floodIsIgnored()
{
    ToastThrottle throttle;
    const QString id = u"spam"_s;
    int shown = 0;
    int folded = 0;
    int ignored = 0;
    for (int i = 0; i < 1000; ++i)
    {
        switch (throttle.offer(id, i))
        {
        case Verdict::Show: ++shown; break;
        case Verdict::Folded: ++folded; break;
        case Verdict::Ignored: ++ignored; break;
        }
    }
    QCOMPARE(shown, 5);
    QCOMPARE(folded, 25);
    QCOMPARE(ignored, 970);
    QCOMPARE(throttle.takeDueFolds(60000).first().count, 25);
    // Still over the intake limit just before the minute is up, and heard again after it.
    QCOMPARE(throttle.offer(id, 59999), Verdict::Ignored);
    QCOMPARE(throttle.offer(id, 60100), Verdict::Show);
}

void CoreNotificationsTest::forgetDropsEverything()
{
    ToastThrottle throttle;
    for (int i = 0; i < 40; ++i) { throttle.offer(u"gone"_s, 0); }
    throttle.offer(u"kept"_s, 0);
    QVERIFY(throttle.nextDue());
    throttle.forget(u"gone"_s);
    QVERIFY(!throttle.nextDue()); // No summary for an app that was removed.
    QVERIFY(throttle.takeDueFolds(90000).isEmpty());
    QCOMPARE(throttle.offer(u"gone"_s, 1), Verdict::Show);
    throttle.forget(u"never seen"_s);
}

void CoreNotificationsTest::aTrayClickMeansTheLastAlertOnlyWithoutDoubt()
{
    LastAlert last;
    QCOMPARE(last.clicked(0), std::nullopt); // Nothing was shown.
    last.shown(u"teams"_s, 1000);
    last.shown(u"teams"_s, 2000);
    QCOMPARE(last.clicked(3000), u"teams"_s);
    last.shown(u"slack"_s, 4000);
    QCOMPARE(last.clicked(5000), std::nullopt); // It may be the one of Teams.
    last.shown(u"teams"_s, 6000);
    last.shown(u"teams"_s, 13000);
    QCOMPARE(last.clicked(13500), std::nullopt); // Slack's is not old enough.
    QCOMPARE(last.clicked(14001), u"teams"_s);
    QCOMPARE(last.clicked(900000), u"teams"_s);
}

QTEST_GUILESS_MAIN(CoreNotificationsTest)
#include "tst_core_notifications.moc"
