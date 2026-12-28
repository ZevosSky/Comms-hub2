/**
 * @file tst_core_pace.cpp
 * @brief How fast a page may draw: every situation there is, checked against the promises, not against the code.
 */
#include "core/Pace.h"

#include <QTest>

using namespace hub;
using Word = PageSituation::Word;

class PaceTest : public QObject
{
    Q_OBJECT

private slots:
    void everySituationKeepsThePromises()
    {
        int slow = 0;
        int all = 0;
        for (int bits = 0; bits < 128; ++bits)
        {
            for (const qint64 unseenMs : { qint64(0), UnseenGraceMs - 1, UnseenGraceMs, qint64(3600000) })
            {
                for (const qint64 restMs : { qint64(0), UseGraceMs - 1, UseGraceMs, qint64(3600000) })
                {
                    for (const Word word : { Word::Unknown, Word::Rests, Word::Busy })
                    {
                        PageSituation page;
                        page.selected = bits & 1;
                        page.fullScreen = bits & 2;
                        page.windowOpen = bits & 4;
                        page.loading = bits & 8;
                        page.audible = bits & 16;
                        page.windowActive = bits & 32;
                        page.maySlow = bits & 64;
                        page.word = word;
                        page.unseenMs = unseenMs;
                        page.restMs = restMs;
                        const Pace pace = paceOf(page);
                        ++all;
                        if (!page.selected) { QCOMPARE(pace, Pace::Hidden); continue; }
                        if (page.fullScreen) { QCOMPARE(pace, Pace::Full); continue; }     // Its film goes on when the dock below it goes away.
                        if (!page.windowOpen) { QCOMPARE(pace, Pace::Hidden); continue; }
                        const bool isWorking = page.loading || page.audible || word != Word::Rests;
                        if (isWorking) { QCOMPARE(pace, Pace::Full); }                     // Calls, sound, films, typed text, no answer.
                        if (pace == Pace::Hidden) { QVERIFY(unseenMs >= UnseenGraceMs); }  // Never while it can be seen.
                        else if (!isWorking) { QVERIFY(unseenMs < UnseenGraceMs); }        // Always when it can't.
                        if (pace == Pace::Slow) { ++slow; QVERIFY(page.maySlow && !page.windowActive && restMs >= UseGraceMs); }
                    }
                }
            }
        }
        QCOMPARE(all, 128 * 4 * 4 * 3);
        QCOMPARE(slow, 1 * 2 * 2); // One set of bits, two times without use that are long enough, two at which the window still counts as seen.
    }

    void theSwitchChangesNothingElse()
    {
        for (int bits = 0; bits < 64; ++bits)
        {
            for (const Word word : { Word::Unknown, Word::Rests, Word::Busy })
            {
                for (const qint64 ms : { qint64(0), qint64(3600000) })
                {
                    PageSituation page { bool(bits & 1), bool(bits & 2), bool(bits & 4), bool(bits & 8), bool(bits & 16), word, 0, bool(bits & 32), ms, true };
                    page.unseenMs = ms == 0 ? 3600000 : 0;
                    const Pace on = paceOf(page);
                    page.maySlow = false;
                    QCOMPARE(paceOf(page), on == Pace::Slow ? Pace::Full : on);
                }
            }
        }
    }

    void aPageNobodyAskedRunsAtFullSpeed() { QCOMPARE(paceOf({}), Pace::Full); }
};

QTEST_GUILESS_MAIN(PaceTest)
#include "tst_core_pace.moc"
