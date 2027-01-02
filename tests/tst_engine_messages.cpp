/**
 * @file tst_engine_messages.cpp
 * @brief What both engines decide alike: the boxes of a page, and the questions to its frames over DevTools. Needs no page.
 */
#include "boxes/Box.h"
#include "engine/common/DevToolsInquiry.h"
#include "engine/common/GuestAnswer.h"
#include "engine/common/PageMessages.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QLineEdit>
#include <QMap>
#include <QPointer>
#include <QPushButton>
#include <QTest>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

using namespace Qt::StringLiterals;
using namespace hub;

namespace
{

using Kind = PageMessages::Kind;

const QUrl Own(u"https://mail.example/inbox"_s);
const QUrl Stranger(u"https://ads.example/x"_s);

/** A window with one page in it, as the app shows them. */
struct Desk
{
    Desk()
    {
        window.resize(500, 400);
        auto* layout = new QVBoxLayout(&window);
        layout->addWidget(&place);
        page.setParent(&place);
        window.show();
    }

    PageMessages::Page about()
    {
        return { .name = u"Mail"_s, .url = [] { return Own; }, .isInFront = [this] { return isInFront(page, nullptr); },
                 .widget = [this] { return &page; }, .leaveFullScreen = [this] { ++leftFullScreen; } };
    }

    /** Everything that was answered, in order. */
    void ask(Kind kind, const QUrl& origin = Own)
    {
        messages->ask({ kind, origin, u"Text"_s, u"Proposal"_s }, [this](const PageMessages::Answer& answer)
        { answers.append(answer.yes ? u"yes"_s + answer.text : u"no"_s); });
    }

    Box* box() const
    {
        for (QWidget* one : QApplication::topLevelWidgets())
        {
            if (auto* found = qobject_cast<Box*>(one); found && found->isVisible()) { return found; }
        }
        return nullptr;
    }

    QStringList take() { return std::exchange(answers, {}); }

    QWidget window;
    QWidget place;
    QWidget page;
    qint64 now = 0;
    int leftFullScreen = 0;
    QStringList answers;
    std::unique_ptr<PageMessages> messages = std::make_unique<PageMessages>(about(), [this] { return now; });
};

QJsonObject treeOf(const QStringList& frames)
{
    QJsonArray children;
    for (const QString& id : frames) { children.append(QJsonObject { { u"frame"_s, QJsonObject { { u"id"_s, id } } } }); }
    return { { u"frameTree"_s, QJsonObject { { u"frame"_s, QJsonObject { { u"id"_s, u"root"_s } } }, { u"childFrames"_s, children } } } };
}

QJsonObject valued(const QJsonValue& value)
{
    return { { u"result"_s, QJsonObject { { u"value"_s, value } } } };
}

QString guest(bool draft, int captures = 0, bool veto = false)
{
    return u"{\"draft\":%1,\"captures\":%2,\"veto\":%3}"_s.arg(draft ? u"true"_s : u"false"_s).arg(captures).arg(veto ? u"true"_s : u"false"_s);
}

/** A browser on paper: sessions with frames in them, each with what guest.js would say. */
struct Browser
{
    struct Session
    {
        QJsonValue own;                                     ///< Of the frame at its root.
        QMap<QString, QJsonValue> frames;                   ///< The others that share its process.
        QStringList children;                               ///< Sessions that it announces.
    };

    bool send(const QString& session, const QString& method, const QJsonObject& parameters, DevToolsInquiry::Reply reply)
    {
        log.append(session + u' ' + method);
        gestures = gestures || parameters["userGesture"_L1].toBool();
        if (refuses == method) { return false; }
        // Chromium refuses to end it with one, and leaves the sessions open.
        if (method == "Target.setAutoAttach"_L1 && !parameters["autoAttach"_L1].toBool() && !parameters.contains("filter"_L1)) { attached = false; }
        QTimer::singleShot(stepMs, &context, [this, session, method, parameters, reply = std::move(reply)]
        {
            if (silent == session + u' ' + method) { return; }
            const auto here = sessions.constFind(session);
            if (here == sessions.cend() || fails == method) { reply(nullptr); return; }
            const QString frame = parameters["frameId"_L1].toString();
            const QJsonValue node = parameters["backendNodeId"_L1];
            QJsonObject result;
            if (method == "Target.setAutoAttach"_L1 && parameters["autoAttach"_L1].toBool())
            {
                if (session.isEmpty() && std::exchange(attached, true)) { reply(&result); return; }
                for (const QString& child : here->children) { open(child); }
            }
            else if (method == "Runtime.evaluate"_L1) { result = valued(here->own); }
            else if (method == "Page.getFrameTree"_L1) { result = treeOf(here->frames.keys()); }
            else if (method == "DOM.getFrameOwner"_L1) { result = { { u"backendNodeId"_s, here->frames.keys().indexOf(frame) + 1 } }; }
            else if (method == "DOM.describeNode"_L1)
            {
                result = { { u"node"_s, moved ? QJsonObject() : QJsonObject { { u"contentDocument"_s, QJsonObject { { u"backendNodeId"_s, node } } } } } };
            }
            else if (method == "DOM.resolveNode"_L1) { result = { { u"object"_s, QJsonObject { { u"objectId"_s, QString::number(node.toInt()) } } } }; }
            else if (method == "Runtime.callFunctionOn"_L1) { result = valued(here->frames.values().at(parameters["objectId"_L1].toString().toInt() - 1)); }
            reply(&result);
        });
        return true;
    }

    void open(const QString& session)
    {
        inquiry->sessionOpened({ { u"sessionId"_s, session }, { u"targetInfo"_s, QJsonObject { { u"type"_s, u"iframe"_s } } } });
    }

    void close(const QString& session) { inquiry->sessionClosed({ { u"sessionId"_s, session } }); }

    /** The one answer, or nothing. */
    std::optional<GuestState> ask(bool askUnload = true, int timeoutMs = 5000)
    {
        QList<GuestState> answers;
        inquiry->query(askUnload, timeoutMs, [&answers](GuestState state) { answers.append(state); });
        const bool atOnce = !answers.isEmpty();
        if (atOnce || !QTest::qWaitFor([&] { return !answers.isEmpty(); }, 5000)) { inquiry->clear(); return std::nullopt; }
        QTest::qWait(20);
        return answers.size() == 1 ? std::optional(answers.first()) : std::nullopt;
    }

    QMap<QString, Session> sessions { { QString(), { guest(false), {}, {} } } };
    int known = 0;
    QStringList log;
    bool gestures = false;
    bool attached = false;                                  ///< Sessions are announced once.
    int stepMs = 0;                                         ///< For each answer.
    bool moved = false;                                     ///< The frames have left for another process in between.
    QString refuses;                                        ///< This method cannot even be sent.
    QString fails;                                          ///< This one is answered with an error.
    QString silent;                                         ///< "session method" that never gets an answer.
    QObject context;
    std::unique_ptr<DevToolsInquiry> inquiry = std::make_unique<DevToolsInquiry>(
        [this](const QString& session, const QString& method, const QJsonObject& parameters, DevToolsInquiry::Reply reply)
        { return send(session, method, parameters, std::move(reply)); }, [this] { return known; });
};

} // namespace

class TestMessages : public QObject
{
    Q_OBJECT

private slots:
    void cleanup()
    {
        for (QWidget* one : QApplication::topLevelWidgets()) { if (auto* box = qobject_cast<Box*>(one)) { box->close(); } }
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    // ---- Boxes

    void answersWhatIsAskedInFront()
    {
        Desk desk;
        desk.ask(Kind::Alert);
        QVERIFY(desk.box());
        QCOMPARE(desk.box()->text(), u"Mail (https://mail.example) says:"_s);
        QCOMPARE(desk.leftFullScreen, 1);                   // Or it would lie behind the film.
        QVERIFY(desk.answers.isEmpty());
        desk.box()->accept();
        QCOMPARE(desk.answers.size(), 1);
        QVERIFY(!desk.box());
        desk.take();

        desk.ask(Kind::Confirm);
        QCOMPARE(desk.box()->text(), u"Mail (https://mail.example) asks:"_s);
        desk.box()->accept();
        desk.ask(Kind::Confirm);
        desk.box()->reject();
        QCOMPARE(desk.take(), QStringList({ u"yes"_s, u"no"_s }));

        desk.ask(Kind::Prompt);
        QVERIFY(qobject_cast<TextBox*>(desk.box()));
        desk.box()->findChild<QLineEdit*>()->setText(u"typed"_s);
        desk.box()->accept();
        QCOMPARE(desk.take(), QStringList { u"yestyped"_s });
    }

    void refusesToTypeForStrangers()
    {
        Desk desk;
        desk.ask(Kind::Prompt, Stranger);
        QCOMPARE(desk.box()->text(), u"https://ads.example, a page inside Mail, asked you to type something."_s);
        QVERIFY(!desk.box()->findChild<QLineEdit*>());
        QCOMPARE(desk.box()->buttons().size(), 1);
        desk.box()->accept();
        QCOMPARE(desk.take(), QStringList { u"no"_s });
        desk.ask(Kind::Alert, QUrl(u"about:srcdoc"_s));
        QCOMPARE(desk.box()->text(), u"A page inside Mail says:"_s);
    }

    void nobodyWaitsForAPageOutOfSight_data()
    {
        QTest::addColumn<QString>("how");
        QTest::newRow("another app is in front") << u"away"_s;
        QTest::newRow("hidden window") << u"hidden"_s;
        QTest::newRow("minimised window") << u"minimised"_s;
    }

    void nobodyWaitsForAPageOutOfSight()
    {
        QFETCH(const QString, how);
        // While a box is open: it goes with the page, and the page goes on.
        for (const Kind kind : { Kind::Alert, Kind::Confirm, Kind::Prompt, Kind::Leave })
        {
            Desk desk;                                      // For each, or a late word about the last window still counts for this one.
            QVERIFY(QTest::qWaitForWindowExposed(&desk.window));
            desk.ask(kind);
            const QPointer<Box> box = desk.box();
            QVERIFY(box);
            if (how == "away"_L1) { desk.page.setParent(nullptr); }
            else if (how == "hidden"_L1) { desk.window.hide(); }
            else { desk.window.showMinimized(); }
            QTRY_COMPARE(desk.answers, QStringList { u"no"_s });
            desk.take();
            QTRY_VERIFY(!box);
            // Before: there is none.
            for (const Kind next : { Kind::Alert, Kind::Confirm, Kind::Prompt, Kind::Leave }) { desk.ask(next); }
            QVERIFY(!desk.box());
            QCOMPARE(desk.take(), QStringList({ u"no"_s, u"no"_s, u"no"_s, u"no"_s }));
        }
    }

    void aPageKeepsItsBoxWhileItIsMoved()
    {
        Desk desk;
        desk.ask(Kind::Confirm);
        desk.page.setParent(nullptr);
        desk.page.setParent(&desk.place);
        desk.page.show();
        QTest::qWait(50);
        QVERIFY(desk.box());
        QVERIFY(desk.answers.isEmpty());
    }

    void aBoxGoesWhenItsPageMovesToAnotherWindow_data()
    {
        QTest::addColumn<bool>("goesFirst");
        QTest::newRow("from the dock, whose window goes first") << true;    // The next one may be made where it was.
        QTest::newRow("to the dock, and the window goes later") << false;
    }

    /** Windows ends the box with the window, and says nothing. The page would stand still for ever. */
    void aBoxGoesWhenItsPageMovesToAnotherWindow()
    {
        QFETCH(const bool, goesFirst);
        for (const Kind kind : { Kind::Alert, Kind::Confirm, Kind::Prompt, Kind::Leave })
        {
            std::optional<QWidget> dock(std::in_place);
            QWidget other;
            Desk desk;                                      // The last one, so that its page is out of them before they go.
            desk.page.setParent(&*dock);
            dock->show();
            desk.page.show();
            desk.ask(kind);
            const QPointer<Box> box = desk.box();
            QVERIFY(box);

            desk.page.setParent(nullptr);
            if (goesFirst) { dock.emplace(); }
            QWidget* const next = goesFirst ? &*dock : &other;
            desk.page.setParent(next);
            desk.page.show();
            next->show();
            QVERIFY(isInFront(desk.page, nullptr));
            QTRY_COMPARE(desk.answers, QStringList { u"no"_s });
            QTRY_VERIFY(!box);
            desk.take();

            // The page goes on, and somebody sees what it asks next.
            desk.ask(kind);
            QVERIFY(desk.box());
            QCOMPARE(desk.box()->parentWidget()->window(), next);
            QTest::qWait(50);
            QVERIFY(desk.answers.isEmpty());
            desk.box()->done(1);
            QVERIFY(desk.take().constFirst().startsWith(u"yes"_s) || kind == Kind::Alert);
        }
    }

    /** It asks the next one in the very moment of the answer, and the page has told more than once that it has moved. */
    void theNextBoxComesInTheNewWindow()
    {
        QWidget other;
        Desk desk;
        desk.messages->ask({ Kind::Confirm, Own, {}, {} }, [&](const PageMessages::Answer& answer)
        {
            desk.answers.append(answer.yes ? u"yes"_s : u"no"_s);
            desk.ask(Kind::Prompt);
        });
        desk.page.setParent(&other);
        other.show();
        desk.page.show();
        desk.page.setEnabled(false);
        desk.page.setEnabled(true);
        QTRY_COMPARE(desk.answers, QStringList { u"no"_s });
        QTest::qWait(50);
        QVERIFY(qobject_cast<TextBox*>(desk.box()));
        QCOMPARE(desk.box()->parentWidget()->window(), &other);
        QCOMPARE(desk.answers.size(), 1);
        desk.box()->accept();
        QCOMPARE(desk.take().constLast(), u"yesProposal"_s);
    }

    /** A window that a page has opened stays when the program changes between the dock and the full window. */
    void theBoxOfAnotherWindowStays()
    {
        QWidget other;
        Desk popup;
        Desk desk;
        popup.ask(Kind::Confirm);
        QVERIFY(popup.box());
        desk.page.setParent(&other);
        desk.window.hide();
        other.show();
        desk.page.show();
        QTest::qWait(50);
        QVERIFY(popup.box());
        QVERIFY(popup.answers.isEmpty());
    }

    /** On Wayland it is not shown before the user is back (Sheet::setVisible()), and by then the page may be in the other window. */
    void aBoxThatIsNotShownYetGoesAlong()
    {
        QWidget other;
        Desk desk;
        desk.ask(Kind::Confirm);
        const QPointer<Box> box = desk.box();
        box->hide();
        desk.page.setParent(&other);
        other.show();
        desk.page.show();
        QTest::qWait(50);
        box->show();
        desk.page.setEnabled(false);
        desk.page.setEnabled(true);
        QTest::qWait(50);
        QVERIFY(box && box->isVisible());
        QVERIFY(desk.answers.isEmpty());
    }

    void whoeverAsksThePageLearnsOfItsBoxes()
    {
        Desk desk;
        const int before = desk.messages->mark();
        QVERIFY(!desk.messages->wasOpenSince(before));
        desk.ask(Kind::Leave);
        const int during = desk.messages->mark();
        QVERIFY(desk.messages->wasOpenSince(before));
        QVERIFY(desk.messages->wasOpenSince(during));
        desk.box()->reject();
        QVERIFY(desk.messages->wasOpenSince(before));       // It had less time to answer than it seems.
        QVERIFY(desk.messages->wasOpenSince(during));
        QVERIFY(!desk.messages->wasOpenSince(desk.messages->mark()));
        // One that nobody sees held nobody up.
        const int after = desk.messages->mark();
        desk.page.setParent(nullptr);
        desk.ask(Kind::Alert);
        QVERIFY(!desk.messages->wasOpenSince(after));
    }

    void noBoxOutlivesItsPage()
    {
        Desk desk;
        desk.ask(Kind::Confirm);
        QPointer<Box> box = desk.box();
        desk.messages.reset();
        QCOMPARE(desk.take(), QStringList { u"no"_s });
        QVERIFY(!desk.box());
        QTRY_VERIFY(!box);

        // The window takes its boxes along without asking them.
        auto other = std::make_unique<Desk>();
        QStringList answers;
        other->messages->ask({ Kind::Confirm, Own, {}, {} }, [&](const PageMessages::Answer& answer) { answers.append(answer.yes ? u"yes"_s : u"no"_s); });
        delete other->box();
        QCOMPARE(answers, QStringList { u"no"_s });
        other.reset();
        QCOMPARE(answers.size(), 1);

        // Whoever hears the answer may take everything down.
        desk.messages = std::make_unique<PageMessages>(desk.about(), [] { return qint64(0); });
        desk.messages->ask({ Kind::Confirm, Own, {}, {} }, [&](const PageMessages::Answer& answer)
        {
            desk.answers.append(answer.yes ? u"yes"_s : u"no"_s);
            desk.messages.reset();
        });
        desk.box()->accept();
        QCOMPARE(desk.take(), QStringList { u"yes"_s });
    }

    /** Qt WebEngine has no signal for a new document. A script in its head can ask before anybody has noticed it. */
    void theBoxOfANewDocumentStaysWhenTheNewsComesLate()
    {
        Desk desk;
        desk.ask(Kind::Confirm);
        desk.messages->documentChanged();
        QVERIFY(desk.box());
        QVERIFY(desk.answers.isEmpty());
        desk.box()->accept();
        QCOMPARE(desk.take(), QStringList { u"yes"_s });
    }

    void oneBoxAtATime()
    {
        Desk desk;
        desk.ask(Kind::Confirm);
        Box* const first = desk.box();
        desk.ask(Kind::Confirm, Stranger);
        desk.ask(Kind::Leave);
        QCOMPARE(desk.take(), QStringList({ u"no"_s, u"no"_s }));
        QCOMPARE(desk.box(), first);
        first->accept();
        QCOMPARE(desk.take(), QStringList { u"yes"_s });

        // The next one comes in the very moment of the answer, and the end of the first does not touch it.
        QStringList answers;
        desk.messages->ask({ Kind::Confirm, Own, {}, {} }, [&](const PageMessages::Answer&) { desk.ask(Kind::Confirm); });
        desk.box()->accept();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QTest::qWait(20);
        QVERIFY(desk.box());
        QVERIFY(desk.answers.isEmpty());
        desk.box()->accept();
        QCOMPARE(desk.take(), QStringList { u"yes"_s });
    }

    void aPageThatGoesOnAskingIsSilenced()
    {
        Desk desk;
        for (int shown = 0; shown < 4; ++shown)
        {
            desk.ask(Kind::Alert);
            QVERIFY(desk.box());
            desk.box()->accept();
        }
        desk.take();
        desk.ask(Kind::Alert);
        QVERIFY(!desk.box());
        desk.now += 60000;
        desk.ask(Kind::Alert);                              // It has lost the right, however long it waits.
        QVERIFY(!desk.box());
        QCOMPARE(desk.take().size(), 2);
        desk.ask(Kind::Leave);                              // Which is nothing against the question about its text.
        QVERIFY(desk.box());
        desk.box()->reject();
        desk.messages->documentChanged();
        desk.ask(Kind::Alert);
        QVERIFY(desk.box());
    }

    /** "Send without the attachment?" must not fail because of an advert. */
    void aStrangerDoesNotSilenceTheApp()
    {
        Desk desk;
        for (int shown = 0; shown < 4; ++shown)
        {
            desk.ask(Kind::Alert, QUrl(u"https://ads%1.example/"_s.arg(shown))); // Of many names.
            QVERIFY(desk.box());
            desk.box()->accept();
        }
        desk.ask(Kind::Alert, Stranger);
        QVERIFY(!desk.box());
        desk.take();
        for (const Kind kind : { Kind::Confirm, Kind::Leave })
        {
            desk.ask(kind);
            QVERIFY(desk.box());
            desk.box()->done(1);
            QCOMPARE(desk.take(), QStringList { u"yes"_s });
        }
        // Nor does the app silence a stranger.
        desk.messages->documentChanged();
        desk.now += 60000;
        for (int asked = 0; asked < 5; ++asked) { desk.ask(Kind::Alert); if (desk.box()) { desk.box()->accept(); } }
        desk.ask(Kind::Confirm, Stranger);
        QVERIFY(desk.box());
    }

    // ---- Leaving

    void aStrangerAsksAboutLeavingInItsOwnName()
    {
        Desk desk;
        desk.ask(Kind::Leave);
        QCOMPARE(desk.box()->detail(), u"Mail says that you have changes there that may not be saved."_s);
        desk.box()->reject();
        desk.ask(Kind::Leave, Stranger);
        QCOMPARE(desk.box()->detail(), u"https://ads.example, a page inside Mail, says that you have changes there that may not be saved."_s);
        desk.box()->reject();
        QCOMPARE(desk.take(), QStringList({ u"no"_s, u"no"_s }));

        // It has no more boxes for this than for anything else, and in the end it holds nobody.
        for (int shown = 1; shown < 4; ++shown) { desk.ask(Kind::Alert, Stranger); QVERIFY(desk.box()); desk.box()->accept(); }
        desk.take();
        for (int asked = 0; asked < 3; ++asked)
        {
            desk.ask(Kind::Leave, Stranger);
            QVERIFY(!desk.box());
            desk.now += 60000;
        }
        QCOMPARE(desk.take(), QStringList({ u"yes"_s, u"yes"_s, u"yes"_s }));
    }

    /** Qt WebEngine tells "Leave this page?" by its words, and a stranger may say them at any time. */
    void aStrangerDoesNotTakeTheAnswerOfTheApp()
    {
        Desk desk;
        desk.window.hide();
        desk.messages->appNavigates();
        desk.ask(Kind::Leave, Stranger);
        desk.ask(Kind::Leave);
        QCOMPARE(desk.take(), QStringList({ u"yes"_s, u"yes"_s }));
        desk.ask(Kind::Leave, Stranger);
        QCOMPARE(desk.take(), QStringList { u"no"_s });
    }

    /** The rule is: nothing that was typed is lost, and nobody is held. */
    void aPageOutOfSightKeepsWhatWasTyped()
    {
        Desk desk;
        desk.window.hide();
        desk.ask(Kind::Leave);                              // By itself, as when its session has run out.
        QCOMPARE(desk.take(), QStringList { u"no"_s });
        desk.messages->appNavigates();                      // After the person has agreed.
        desk.ask(Kind::Leave);
        QCOMPARE(desk.take(), QStringList { u"yes"_s });
        desk.ask(Kind::Leave);                              // The yes was for one time.
        QCOMPARE(desk.take(), QStringList { u"no"_s });
        desk.messages->appNavigates();
        desk.now += 10000;                                  // And not for later.
        desk.ask(Kind::Leave);
        QCOMPARE(desk.take(), QStringList { u"no"_s });
        desk.messages->appNavigates();
        desk.messages->documentChanged();                   // It had nothing against leaving, and this is another one.
        desk.ask(Kind::Leave);
        QCOMPARE(desk.take(), QStringList { u"no"_s });
        QVERIFY(!desk.box());
    }

    void inFrontThePersonDecidesAboutLeaving()
    {
        Desk desk;
        desk.ask(Kind::Leave);
        QVERIFY(desk.box());
        QCOMPARE(desk.box()->text(), u"Leave this page?"_s);
        QVERIFY(!desk.box()->detail().contains(u"Text"_s)); // Not a word of the page's.
        QCOMPARE(desk.box()->defaultButton()->text(), u"Stay"_s);
        desk.box()->accept();                               // What Enter does.
        QCOMPARE(desk.take(), QStringList { u"no"_s });
        desk.ask(Kind::Leave);
        desk.box()->done(1);
        QCOMPARE(desk.take(), QStringList { u"yes"_s });

        // A page that asks on and on stays where it is, and the app's own way out still asks.
        desk.now += 60000;
        for (int shown = 0; shown < 4; ++shown) { desk.ask(Kind::Leave); QVERIFY(desk.box()); desk.box()->reject(); }
        desk.ask(Kind::Leave);
        QVERIFY(!desk.box());
        desk.messages->appNavigates();
        desk.ask(Kind::Leave);
        QVERIFY(desk.box());
        desk.box()->reject();
        QCOMPARE(desk.take(), QStringList({ u"no"_s, u"no"_s, u"no"_s, u"no"_s, u"no"_s, u"no"_s }));
        desk.now += 60000;                                  // Not for good: a link would do nothing for ever.
        desk.ask(Kind::Leave);
        QVERIFY(desk.box());
    }

    void whoeverAgreedToLeaveIsNotAskedAgain()
    {
        Desk desk;
        const auto leave = [&](int button)
        {
            desk.ask(Kind::Leave);
            if (Box* const box = desk.box()) { box->done(button); return true; }
            return false;
        };
        desk.messages->appNavigates();
        QVERIFY(leave(1));
        desk.now += 60000;                                  // The app's own question took its time.
        desk.messages->appNavigates(true);
        QVERIFY(!leave(0));
        QCOMPARE(desk.take(), (QStringList { u"yes"_s, u"yes"_s }));

        // Only the same step once more, only after a yes, and only while it is the same page.
        desk.messages->appNavigates();
        QVERIFY(leave(0));
        desk.messages->appNavigates(true);
        QVERIFY(leave(1));
        desk.ask(Kind::Leave);                              // The page's own wish.
        QVERIFY(desk.box());
        desk.box()->done(1);
        desk.messages->documentChanged();
        desk.messages->appNavigates(true);
        QVERIFY(leave(0));
        QCOMPARE(desk.take(), (QStringList { u"no"_s, u"yes"_s, u"yes"_s, u"no"_s }));
    }

    // ---- Answers of guest.js

    void readsOnlyRealAnswers()
    {
        const auto good = readGuestAnswer(guest(true, 3, true), true);
        QVERIFY(good && good->answered && good->draft && good->vetoesUnload);
        QCOMPARE(good->captures, 3);
        QVERIFY(!readGuestAnswer(guest(true, 3, true), false)->vetoesUnload);
        QCOMPARE(readGuestAnswer(guest(false, -5), true)->captures, 0);
        QCOMPARE(readGuestAnswer(guest(false, 2000000000), true)->captures, MaxGuestCaptures);
        for (const QString& bad : { QString(), u"null"_s, u"{}"_s, u"[]"_s, u"{\"draft\":1,\"captures\":0,\"veto\":false}"_s, guest(false) + QString(300, u' ') })
        {
            QVERIFY2(!readGuestAnswer(bad, true), qPrintable(bad));
        }
    }

    // ---- Questions over DevTools

    void asksEveryFrameWithoutAClick()
    {
        Browser browser;
        QCOMPARE(browser.ask()->draft, false);
        QVERIFY(browser.ask()->answered);

        // In a frame of the same process, in one of another, and in one inside that.
        for (const QString& place : { u"same"_s, u"other"_s, u"nested"_s, u"in the other"_s })
        {
            browser.known = 4;
            browser.sessions = {
                { QString(), { guest(false, 1), { { u"a"_s, guest(place == u"same"_s, 1) } }, { u"S1"_s } } },
                { u"S1"_s, { guest(place == u"other"_s, 1), { { u"b"_s, guest(place == u"in the other"_s, 1) } }, { u"S2"_s } } },
                { u"S2"_s, { guest(place == u"nested"_s, 1), {}, {} } },
            };
            const auto state = browser.ask();
            QVERIFY(state && state->answered);
            QVERIFY2(state->draft, qPrintable(place));
            QCOMPARE(state->captures, 5);
        }
        QVERIFY(!browser.gestures);
        // Everything is let go of afterwards, and no part of the protocol was switched on.
        QCOMPARE(browser.log.last(), u" Runtime.releaseObjectGroup"_s);
        QVERIFY(browser.log.filter(u".enable"_s).isEmpty());
    }

    void whatWasNotAskedCountsAsNoAnswer()
    {
        const auto answered = [](const std::function<void(Browser&)>& set)
        {
            Browser browser;
            browser.known = 2;
            browser.sessions = {
                { QString(), { guest(false), { { u"a"_s, guest(false) } }, { u"S1"_s } } },
                { u"S1"_s, { guest(false), {}, {} } },
            };
            set(browser);
            const auto state = browser.ask();
            return !state ? u"never"_s : state->answered ? u"yes"_s : u"no"_s;
        };
        QCOMPARE(answered([](Browser&) {}), u"yes"_s);
        // Edge knows of a frame that none of our ways leads to.
        QCOMPARE(answered([](Browser& browser) { browser.known = 3; }), u"no"_s);
        QCOMPARE(answered([](Browser& browser) { browser.known = DevToolsInquiry::MaxFrames + 1; }), u"no"_s);
        for (const QString& method : { u"Target.setAutoAttach"_s, u"Runtime.evaluate"_s, u"Page.getFrameTree"_s, u"DOM.getFrameOwner"_s,
                                       u"DOM.describeNode"_s, u"DOM.resolveNode"_s, u"Runtime.callFunctionOn"_s })
        {
            QCOMPARE(answered([&](Browser& browser) { browser.fails = method; }), u"no"_s);
            QCOMPARE(answered([&](Browser& browser) { browser.refuses = method; }), u"no"_s);
        }
        // guest.js is not there: normal for a frame without scripts, and not for the page itself.
        QCOMPARE(answered([](Browser& browser) { browser.sessions[QString()].frames[u"a"_s] = QJsonValue(); }), u"yes"_s);
        QCOMPARE(answered([](Browser& browser) { browser.sessions[u"S1"_s].own = QJsonValue(); }), u"yes"_s);
        QCOMPARE(answered([](Browser& browser) { browser.sessions[QString()].own = QJsonValue(); }), u"no"_s);
        // It says something else.
        QCOMPARE(answered([](Browser& browser) { browser.sessions[u"S1"_s].own = QString(); }), u"no"_s);
        // It has gone since, or moved to another process and is asked there. Then the engine does not count it any more either.
        for (const QString& method : { u"DOM.getFrameOwner"_s, u"DOM.resolveNode"_s, u"Runtime.callFunctionOn"_s })
        {
            QCOMPARE(answered([&](Browser& browser) { browser.fails = method; browser.known = 1; }), u"yes"_s);
        }
        QCOMPARE(answered([](Browser& browser) { browser.moved = true; browser.known = 1; }), u"yes"_s);
        QCOMPARE(answered([](Browser& browser) { browser.moved = true; }), u"no"_s);
        // Too many to ask them all.
        QCOMPARE(answered([](Browser& browser)
        {
            for (int i = 0; i <= DevToolsInquiry::MaxFrames; ++i) { browser.sessions[QString()].frames.insert(u"f%1"_s.arg(i), guest(false)); }
        }), u"no"_s);
    }

    void aFrameThatHangsOrGoesHoldsNobody()
    {
        Browser browser;
        browser.sessions = { { QString(), { guest(false), {}, { u"S1"_s } } }, { u"S1"_s, { guest(true), {}, {} } } };
        browser.silent = u"S1 Page.getFrameTree"_s;
        const auto late = browser.ask(true, 100);
        QVERIFY(late && !late->answered && late->draft);    // What the others said is still true.
        // It goes while it is asked.
        QTimer::singleShot(100, &browser.context, [&] { browser.close(u"S1"_s); });
        const auto state = browser.ask();
        QVERIFY(state && state->answered);
        // Nobody listens any more.
        bool ran = false;
        browser.inquiry->query(true, 50, [&](GuestState) { ran = true; });
        browser.inquiry->evaluate(u"1"_s, [&](const QJsonValue&) { ran = true; });
        browser.inquiry->clear();
        QTest::qWait(100);
        QVERIFY(!ran);
        // An answer may end everything.
        browser.silent.clear();
        browser.inquiry->query(true, 5000, [&](GuestState) { ran = true; browser.inquiry.reset(); });
        QTRY_VERIFY(ran);
        QTest::qWait(50);
    }

    /** The way to a frame of the same site has five steps. A page that is busy takes its time over each. */
    void aBusyPageMayTakeItsTimeOverEachStep()
    {
        Browser browser;
        browser.known = 1;
        browser.sessions = { { QString(), { guest(false), { { u"a"_s, guest(true) } }, {} } } };
        browser.stepMs = 150;
        const auto state = browser.ask(true, 400);
        QVERIFY(state && state->answered && state->draft);

        // Not for ever: each of these sessions opens the next one.
        for (int i = 0; i < 100; ++i) { browser.sessions[i == 0 ? QString() : u"S%1"_s.arg(i)] = { guest(false), {}, { u"S%1"_s.arg(i + 1) } }; }
        browser.known = 0;
        QElapsedTimer clock;
        clock.start();
        const auto endless = browser.ask(true, 400);
        QVERIFY(endless && !endless->answered);
        QVERIFY2(clock.elapsed() >= WebView::MaxAnswerMs - 50 && clock.elapsed() < WebView::MaxAnswerMs + 1000, qPrintable(QString::number(clock.elapsed())));
    }

    void twoQuestionsAtOnce()
    {
        Browser browser;
        browser.sessions = { { QString(), { guest(false), {}, { u"S1"_s } } }, { u"S1"_s, { guest(true, 0, true), {}, {} } } };
        QList<GuestState> answers;
        const auto add = [&](GuestState state) { answers.append(state); };
        browser.inquiry->query(false, 5000, add);
        // The second begins when the first has already opened the sessions.
        QTRY_VERIFY(browser.log.contains(u"S1 Runtime.evaluate"_s));
        browser.inquiry->query(true, 5000, add);
        QTRY_COMPARE(answers.size(), 2);
        QVERIFY(answers.at(0).answered && answers.at(0).draft && !answers.at(0).vetoesUnload);
        QVERIFY(answers.at(1).answered && answers.at(1).draft && answers.at(1).vetoesUnload);
        QCOMPARE(browser.log.filter(u"releaseObjectGroup"_s).size(), 1);
    }

    void runsAScriptWithoutAClick()
    {
        Browser browser;
        browser.sessions[QString()].own = 2;
        QList<QJsonValue> values;
        browser.inquiry->evaluate(u"1 + 1"_s, [&](const QJsonValue& value) { values.append(value); });
        QVERIFY(values.isEmpty());
        QTRY_COMPARE(values.size(), 1);
        QCOMPARE(values.first().toInt(), 2);
        browser.refuses = u"Runtime.evaluate"_s;
        browser.inquiry->evaluate(u"1 + 1"_s, [&](const QJsonValue& value) { values.append(value); });
        QTRY_COMPARE(values.size(), 2);
        QCOMPARE(values.last().toInt(), 0);
        QVERIFY(!browser.gestures);
    }
};

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    QApplication::setQuitOnLastWindowClosed(false);
    TestMessages tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "tst_engine_messages.moc"
