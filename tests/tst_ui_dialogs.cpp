/**
 * @file tst_ui_dialogs.cpp
 * @brief Dialogs, questions, the dock and pop-out windows, driven with the mouse and the keyboard against a fake application.
 */
#include "boxes/Box.h"
#include "boxes/SecurityKeyBox.h"
#include "boxes/SourceList.h"
#include "ui/Motion.h"
#include "ui/controls/Text.h"
#include "ui/dialogs/ServiceDialog.h"
#include "ui/window/Messages.h"
#include "ui_driver.h"

#include <QBoxLayout>
#include <QClipboard>
#include <QLineEdit>
#include <QListWidget>
#include <QPixmapCache>
#include <QPushButton>
#include <QScreen>
#include <QScrollBar>
#include <QSignalSpy>
#include <QStringListModel>
#include <QStackedWidget>
#include <QStandardItemModel>
#include <QTemporaryDir>
#include <QWindow>

using namespace driver;

class TestUiDialogs : public QObject
{
    Q_OBJECT

private:
    std::unique_ptr<ThemeHost> m_host;

private slots:
    void initTestCase_data() { eachTheme(); }
    void initTestCase() { m_host = std::make_unique<ThemeHost>([] { return 1.0; }); }
    void init()
    {
        QFETCH_GLOBAL(QString, theme);
        wear(theme);
    }
    void cleanup() { expectNoWindows(); }
    void cleanupTestCase() { m_host.reset(); }

    void addDialog()
    {
        Shell shell;
        click(buttonNamed(shell.window.get(), QStringLiteral("Add an app")));
        auto* dialog = shell.window->findChild<ServiceDialog*>();
        QVERIFY(dialog);
        QVERIFY(QTest::qWaitForWindowExposed(dialog));
        // First which app, see tst_ui_picker.cpp. Then the form, filled in.
        QTest::keyClicks(dialog->findChild<QLineEdit*>(), QStringLiteral("start.example.com"));
        QTest::keyClick(dialog->findChild<QLineEdit*>(), Qt::Key_Return);
        settle();
        const QList<QLineEdit*> fields = dialog->findChildren<QLineEdit*>();
        QCOMPARE(fields.size(), 2);
        QLineEdit* name = fields.at(0);
        QLineEdit* address = fields.at(1);
        QCOMPARE(address->text(), QStringLiteral("https://start.example.com/"));
        auto* save = buttonNamed<QPushButton>(dialog, QStringLiteral("Add app"));
        const auto says = [&](const QString& text)
        {
            return shows<Label>(dialog, text);
        };
        QVERIFY(save->isEnabled());
        QTest::keyClick(name, Qt::Key_Delete);              // The name is chosen whole, so that one can type one's own.
        address->clear();
        QVERIFY(!save->isEnabled());
        QVERIFY(!says(QStringLiteral("Give the app a name."))); // no complaints before the user did anything
        QTest::keyClick(name, Qt::Key_Return);
        QVERIFY(says(QStringLiteral("Give the app a name.")));
        QTest::keyClicks(name, QStringLiteral("Wiki"));
        QVERIFY(!says(QStringLiteral("Give the app a name.")));

        QTest::keyClicks(address, QStringLiteral("http://wiki.example.com"));
        QVERIFY(says(QStringLiteral("isn't encrypted (http://)")));
        QVERIFY(save->isEnabled()); // a warning, not an error
        shoot(dialog, QStringLiteral("dialog-warning"));
        for (const char* own : { "http://localhost:3000", "http://127.0.0.1:8096", "http://[::1]:80" }) // Never on any network.
        {
            address->clear();
            QTest::keyClicks(address, QLatin1String(own));
            QVERIFY2(save->isEnabled() && !says(QStringLiteral("isn't encrypted (http://)")), own);
        }
        address->clear();
        QTest::keyClicks(address, QStringLiteral("nas"));
        QVERIFY(says(QStringLiteral("local network name")));
        address->clear();
        QTest::keyClicks(address, QStringLiteral("javascript:alert(1)"));
        QVERIFY(!save->isEnabled());
        address->clear();
        QTest::keyClicks(address, QStringLiteral("wiki.example.com"));

        QTRY_COMPARE(hitAt(save), save);                    // The mouse counts again once a double click would be over.
        click(buttonNamed(dialog, QStringLiteral("Slack")));
        shell.app.saveError = QStringLiteral("There is no room for <b>another</b> app.");
        click(save);
        QCOMPARE(shell.app.lastDraft.name, QStringLiteral("Wiki"));
        QCOMPARE(shell.app.lastDraft.address, QStringLiteral("wiki.example.com"));
        QCOMPARE(shell.app.lastDraft.icon, QStringLiteral("builtin:slack"));
        QVERIFY(shell.app.lastDraft.id.isEmpty());
        QVERIFY(dialog->isVisible());
        QVERIFY(says(shell.app.saveError));
        shoot(dialog, QStringLiteral("dialog-error"));

        QPointer<ServiceDialog> guard(dialog);
        shell.app.saveError.clear();
        click(save);
        settle();
        QVERIFY(!guard); // closed and freed
    }

    void editDialog()
    {
        Shell shell;
        shell.window->editService(QStringLiteral("nobody"));
        QVERIFY(!shell.window->findChild<ServiceDialog*>());
        shell.app.snapshot.services[5].service.keepAlive = true;
        shell.app.draw();
        shell.window->editService(QStringLiteral("app-1"));
        QPointer<ServiceDialog> dialog = shell.window->findChild<ServiceDialog*>();
        QVERIFY(dialog);
        QVERIFY(QTest::qWaitForWindowExposed(dialog));
        shoot(dialog, QStringLiteral("dialog-edit"));
        shell.window->editService(QString()); // must not replace what the user is typing
        settle();
        QCOMPARE(shell.window->findChildren<ServiceDialog*>().size(), 1);

        // An icon that cannot be shown any more is kept, not silently replaced.
        click(buttonNamed(dialog, QStringLiteral("Save")));
        QCOMPARE(shell.app.lastDraft.id, QStringLiteral("app-1"));
        QCOMPARE(shell.app.lastDraft.icon, QStringLiteral("missing.png"));
        QVERIFY(shell.app.lastDraft.keepAlive);
        settle();
        QVERIFY(!dialog);

        // Hiding an app also stops keeping it alive.
        shell.window->editService(QStringLiteral("app-1"));
        dialog = shell.window->findChild<ServiceDialog*>();
        click(buttonNamed(dialog, QStringLiteral("Show on this device")));
        click(buttonNamed(dialog, QStringLiteral("Save")));
        QVERIFY(!shell.app.lastDraft.enabled);
        QVERIFY(!shell.app.lastDraft.keepAlive);
        settle();

        // The app disappears while its dialog is open.
        shell.window->editService(QStringLiteral("app-1"));
        dialog = shell.window->findChild<ServiceDialog*>();
        shell.app.snapshot.services.removeAt(5);
        shell.app.draw();
        settle();
        QVERIFY(!dialog);

        // The window goes while its dialog is open, and while Save is running.
        shell.window->editService(QStringLiteral("app-2"));
        dialog = shell.window->findChild<ServiceDialog*>();
        shell.app.onCall = [&](const QString&)
        {
            shell.app.hosts.clear();
            shell.window.reset();
        };
        QAbstractButton* save = buttonNamed(dialog, QStringLiteral("Save"));
        save->click();
        QVERIFY(!dialog);
    }

    void removalAsksFirst()
    {
        Shell shell;
        shell.app.snapshot.services[5].service.name = QStringLiteral("<b>Bank</b>");
        shell.app.snapshot.activeId = QStringLiteral("app-1");
        shell.app.draw();
        const auto ask = [&]
        {
            QTest::qWait(600); // Rows may have moved, and then a click that comes at once is taken for one meant for another.
            click(buttonNamed(shell.window->findChild<PanelView*>(), QStringLiteral("Remove")));
            return shell.window->findChild<Box*>();
        };
        shell.app.calls.clear();
        Box* box = ask();
        QVERIFY(box);
        for (const QLabel* label : box->findChildren<QLabel*>()) { QCOMPARE(label->textFormat(), Qt::PlainText); }
        QCOMPARE(box->text(), QStringLiteral("Remove <b>Bank</b>?"));
        auto* wipe = buttonNamed(box, QStringLiteral("Also delete its sign-in data and cache"));
        QVERIFY(wipe && !wipe->isChecked());
        shoot(box, QStringLiteral("remove"));
        QTest::keyClick(box, Qt::Key_Return); // the default answer is the harmless one
        settle();
        QCOMPARE(shell.app.calls, QStringList());
        QVERIFY(!shell.window->findChild<Box*>());

        box = ask();
        click(buttonNamed(box, QStringLiteral("Also delete its sign-in data and cache")));
        click(buttonNamed(box, QStringLiteral("Remove")));
        QCOMPARE(shell.app.calls, QStringList { QStringLiteral("remove app-1 wipe") });
        settle();

        // The window goes while the question is open.
        shell.app.snapshot.activeId = QStringLiteral("app-2");
        shell.app.draw();
        QPointer<Box> orphan = ask();
        QVERIFY(orphan);
        shell.app.hosts.clear();
        shell.window.reset();
        QVERIFY(!orphan);
    }

    /** What every box shares, whoever makes it. */
    void boxesAreClearAndSafe()
    {
        Shell shell;
        const QString hostile = QStringLiteral("<img src=x><b>Bank</b> & Co wants\n<a href=\"https://evil.example\">everything</a>");
        QPointer<Box> box = new Box(QStringLiteral("Bank"), hostile, hostile, { QStringLiteral("No & leave"), QStringLiteral("Yes") }, shell.window.get());
        box->setWarning();
        box->open();
        QVERIFY(QTest::qWaitForWindowExposed(box));
        // Nothing a page writes becomes a link, a picture or a key.
        for (const QLabel* label : box->findChildren<QLabel*>())
        {
            QCOMPARE(label->textFormat(), Qt::PlainText);
            QCOMPARE(label->textInteractionFlags(), Qt::NoTextInteraction);
        }
        QCOMPARE(box->text(), hostile);
        QCOMPARE(box->buttons().at(0)->text(), QStringLiteral("No && leave"));
        QCOMPARE(box->accessibleName(), hostile);
        QCOMPARE(box->accessibleDescription(), hostile);
        QVERIFY(shows<QLabel>(box, QStringLiteral("!")));
        // The harmless answer is the solid one, has the focus, and is what Enter, Escape and closing mean.
        QCOMPARE(box->defaultButton(), box->buttons().at(0));
        QVERIFY(box->buttons().at(0)->hasFocus());
        const auto answer = [&](auto&& act, int expected)
        {
            box->open();
            QSignalSpy finished(box, &Box::finished);
            act();
            QCOMPARE(finished.size(), 1);
            QCOMPARE(finished.at(0).at(0).toInt(), expected);
        };
        answer([&] { QTest::keyClick(box, Qt::Key_Return); }, 0);
        answer([&] { QTest::keyClick(box, Qt::Key_Escape); }, 0);
        answer([&] { box->close(); }, 0);
        answer([&] { click(box->buttons().at(1)); }, 1);
        box->setDefault(1);
        answer([&] { QTest::keyClick(box, Qt::Key_Return); }, 1);
        answer([&] { QTest::keyClick(box, Qt::Key_Escape); }, 0);
        delete box;
    }

    /** A click on the ground of a dialog asks the desktop for nothing. Pulling does, once. */
    void theGroundMovesTheDialogOnlyWhenPulled()
    {
        class Watched : public Sheet
        {
        public:
            using Sheet::Sheet;
            int moves = 0;
        protected:
            void moveWithPointer() override { ++moves; }
        };
        Watched sheet(nullptr);
        QLabel text(QStringLiteral("Text"), &sheet);        // It passes on what it has no use for.
        text.setGeometry(20, 20, 200, 40);
        sheet.resize(300, 200);
        sheet.show();
        QVERIFY(QTest::qWaitForWindowExposed(&sheet));
        QWindow* const window = sheet.windowHandle();
        for (const QPoint& at : { QPoint(100, 120), QPoint(60, 40) })
        {
            sheet.moves = 0;
            for (int i = 0; i < 3; ++i) { QTest::mouseClick(window, Qt::LeftButton, {}, at); }
            QTest::mouseMove(window, at + QPoint(60, 0));   // Without a button.
            QCOMPARE(sheet.moves, 0);
            const auto pull = [&](const QPoint& to) { qt_handleMouseEvent(window, to, sheet.mapToGlobal(to), Qt::LeftButton, Qt::NoButton, QEvent::MouseMove, {}, ++QTest::lastMouseTimestamp); QCoreApplication::processEvents(); };
            QTest::mousePress(window, Qt::LeftButton, {}, at);
            pull(at + QPoint(2, 0));
            QCOMPARE(sheet.moves, 0);
            for (int way = 20; way < 60; way += 10) { pull(at + QPoint(way, 0)); }
            QCOMPARE(sheet.moves, 1);
            QTest::mouseRelease(window, Qt::LeftButton, {}, at + QPoint(60, 0));
        }
    }

    void aLongTextLeavesTheButtonsOnTheScreen()
    {
        Shell shell;
        const QString text = QStringLiteral("A page can write as much as it likes. ").repeated(400);
        Box box(QStringLiteral("Bank"), QStringLiteral("Bank says:"), text, { QStringLiteral("OK") }, shell.window.get());
        box.open();
        QVERIFY(QTest::qWaitForWindowExposed(&box));
        const QRect screen = box.screen()->availableGeometry();
        QVERIFY(screen.contains(box.geometry()));
        QVERIFY(box.rect().contains(box.buttons().at(0)->geometry()));
        Box brief(QStringLiteral("Bank"), QStringLiteral("Bank says:"), text.left(150), { QStringLiteral("OK") }, shell.window.get());
        brief.open(); // Three lines need no scrolling.
        QCOMPARE(brief.findChild<QScrollArea*>()->verticalScrollBar()->maximum(), 0);
        QVERIFY(brief.findChild<QLabel*>(QStringLiteral("boxDetail"))->height() > 40);
        brief.reject();
        const QScrollBar* bar = box.findChild<QScrollArea*>()->verticalScrollBar();
        QVERIFY(bar->maximum() > 0);
        QTest::keyClick(&box, Qt::Key_PageDown);
        QVERIFY(bar->value() > 0);
        QTest::keyClick(&box, Qt::Key_PageUp);
        QCOMPARE(bar->value(), 0);
        QGuiApplication::clipboard()->clear();
        QTest::keySequence(&box, QKeySequence::Copy);
        QVERIFY(QGuiApplication::clipboard()->text().endsWith(text));
        shoot(&box, QStringLiteral("box-long"));
    }

    void aBoxThatGetsItsTextLaterLooksTheSame()
    {
        struct Later : Box
        {
            Later() : Box(QStringLiteral("Comms Hub"), {}, {}, { QStringLiteral("Quit") }, nullptr) {}
            using Box::setTexts;
        };
        Later later;
        later.setTexts(QStringLiteral("Waiting"), QStringLiteral("For something."));
        Box box(QStringLiteral("Comms Hub"), QStringLiteral("Waiting"), QStringLiteral("For something."), { QStringLiteral("Quit") }, nullptr);
        QCOMPARE(later.sizeHint(), box.sizeHint());
        later.setTexts(QStringLiteral("Waiting"), {});
        Box bare(QStringLiteral("Comms Hub"), QStringLiteral("Waiting"), {}, { QStringLiteral("Quit") }, nullptr);
        QCOMPARE(later.sizeHint(), bare.sizeHint());
    }

    /** Windows close while somebody looks for the one to share. */
    void whatIsGoneIsNoLongerChosen()
    {
        Shell shell;
        QStandardItemModel windows;
        for (const char* name : { "Bank", "Letter", "Diary" }) { windows.appendRow(new QStandardItem(QLatin1String(name))); }
        struct ListBox : Box { using Box::Box; using Box::body; };
        ListBox box(QStringLiteral("Share"), QStringLiteral("Which one?"), QString(), { QStringLiteral("Cancel"), QStringLiteral("Share") }, shell.window.get());
        auto* const list = new SourceList(&box);
        list->setModel(&windows);
        box.body().addWidget(list);
        list->hide();                                       // Behind another tab, where Qt measures the rows before it has the style sheet.
        box.open();
        QVERIFY(QTest::qWaitForWindowExposed(&box));
        settle();
        list->show();
        settle();
        const auto chosen = [&]
        {
            const QModelIndexList rows = list->selectionModel()->selectedIndexes();
            return rows.isEmpty() ? QString() : rows.constFirst().data().toString();
        };
        const auto pick = [&](int row) { QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, list->visualRect(windows.index(row, 0)).center()); };
        QCOMPARE(chosen(), QString());
        QCOMPARE(list->visualRect(windows.index(1, 0)).height(), list->sizeHintForRow(1)); // As high as they are painted.
        QCOMPARE(list->visualRect(windows.index(1, 0)).top(), list->sizeHintForRow(0));
        pick(1);
        QCOMPARE(chosen(), QStringLiteral("Letter"));
        windows.removeRow(0);                               // Another one: nothing changes.
        QCOMPARE(chosen(), QStringLiteral("Letter"));
        windows.removeRow(0);
        QCOMPARE(windows.rowCount(), 1);
        QCOMPARE(chosen(), QString());                      // Not the diary.
        QVERIFY(!list->currentIndex().isValid());
        pick(0);
        QCOMPARE(chosen(), QStringLiteral("Diary"));
        windows.clear();
        QCOMPARE(chosen(), QString());
    }

    /** Qt puts the rows of a list in place before it knows the style sheet, if there are rows by then. */
    void rowsAreWhereTheyArePainted()
    {
        class ListBox : public Box
        {
        public:
            explicit ListBox(QWidget* parent) : Box(QStringLiteral("List"), QStringLiteral("List"), {}, { QStringLiteral("Cancel"), QStringLiteral("OK") }, parent)
            {
                m_pages = new QStackedWidget(this);
                m_pages->setFixedHeight(200);
                for (QStringListModel& model : m_models)
                {
                    model.setStringList({ QStringLiteral("One"), QStringLiteral("Two"), QStringLiteral("Three") });
                    auto* const list = new SourceList(this);
                    list->setModel(&model);
                    m_pages->addWidget(list);
                    m_lists.append(list);
                }
                body().addWidget(m_pages);
            }
            QStringListModel m_models[2];
            QStackedWidget* m_pages;
            QList<SourceList*> m_lists;
        };
        ListBox box(nullptr);
        box.show();
        QVERIFY(QTest::qWaitForWindowExposed(&box));
        for (int page = 0; page < 2; ++page)
        {
            box.m_pages->setCurrentIndex(page);
            settle();
            const QAbstractItemModel& model = box.m_models[page];
            const SourceList& list = *box.m_lists.at(page);
            for (int row = 0; row < 3; ++row)
            {
                const QRect place = list.visualRect(model.index(row, 0));
                QCOMPARE(place.height(), list.sizeHintForRow(row));
                QCOMPARE(place.top(), row * place.height());
                QCOMPARE(list.indexAt(place.center()).row(), row);
            }
        }
    }

    void aTextBoxAsksForOneLine()
    {
        Shell shell;
        TextBox box(QStringLiteral("Bank"), QStringLiteral("Bank asks:"), QStringLiteral("Your name?"), QStringLiteral("Ann"),
                    { QStringLiteral("Cancel"), QStringLiteral("OK") }, shell.window.get());
        box.setDefault(1);
        box.open();
        auto* field = box.findChild<QLineEdit*>();
        QVERIFY(QTest::qWaitForWindowActive(&box));
        QTRY_VERIFY(field->hasFocus());
        QCOMPARE(field->accessibleName(), QStringLiteral("Your name?"));
        QTest::keyClicks(field, QStringLiteral("Bob")); // What was there is chosen.
        QCOMPARE(box.value(), QStringLiteral("Bob"));
        QSignalSpy finished(&box, &Box::finished);
        QTest::keyClick(field, Qt::Key_Return);
        QCOMPARE(finished.at(0).at(0).toInt(), 1);
    }

    /** It begins without a text, and gets one. Then everything stands as far apart as in a box that had it from the start. */
    void aSecurityKeyBoxHasTheGapsOfTheOthers()
    {
        using Step = SecurityKeyBox::Step;
        Shell shell;
        const auto gapOf = [](const Box& box)
        {
            const auto* text = box.findChild<PlainText*>(QStringLiteral("boxText"));
            const auto* detail = box.findChild<PlainText*>(QStringLiteral("boxDetail"));
            return detail->mapTo(&box, QPoint()).y() - text->geometry().bottom() - 1;
        };
        Box usual(QStringLiteral("Bank"), QStringLiteral("Touch your security key"), QStringLiteral("bank.example asks for it."), { QStringLiteral("Cancel") }, shell.window.get());
        usual.open();
        const int gap = gapOf(usual);
        QVERIFY(gap > 0);
        usual.reject();
        // One without a text has no room for it either.
        Box bare(QStringLiteral("Bank"), QStringLiteral("Touch your security key"), {}, { QStringLiteral("Cancel") }, shell.window.get());
        bare.open();
        QCOMPARE(bare.buttons().at(0)->y() - bare.findChild<PlainText*>(QStringLiteral("boxText"))->geometry().bottom() - 1, 22);
        bare.reject();

        SecurityKeyBox box(QStringLiteral("Bank"), QStringLiteral("bank.example"), shell.window.get());
        box.open();
        QCOMPARE(gapOf(box), gap);
        const auto below = [&](const QWidget* one)
        {
            const auto* detail = box.findChild<PlainText*>(QStringLiteral("boxDetail"));
            return one->mapTo(&box, QPoint()).y() - detail->mapTo(&box, QPoint()).y() - detail->height();
        };
        box.setState({ .step = Step::Pin });
        settle();
        QCOMPARE(gapOf(box), gap);
        const int form = below(box.focusWidget());
        QVERIFY(form >= 8);
        box.setState({ .step = Step::Account, .accounts = { QStringLiteral("ann@bank.example"), QStringLiteral("bob@bank.example") } });
        settle();
        QCOMPARE(gapOf(box), gap);
        QCOMPARE(below(box.findChild<QListWidget*>()), form);
        box.reject();
    }

    void aSecurityKeyBoxSaysWhatToDo()
    {
        using Step = SecurityKeyBox::Step;
        Shell shell;
        SecurityKeyBox box(QStringLiteral("Bank"), QStringLiteral("bank.example"), shell.window.get());
        QPushButton* const cancel = box.buttons().at(0);
        QPushButton* const go = box.buttons().at(1);
        QSignalSpy finished(&box, &Box::finished);
        QSignalSpy pins(&box, &SecurityKeyBox::pinEntered);
        QSignalSpy accounts(&box, &SecurityKeyBox::accountChosen);
        QSignalSpy retries(&box, &SecurityKeyBox::retried);
        QVERIFY(!SecurityKeyBox::isOpen());
        box.show();
        QVERIFY(QTest::qWaitForWindowActive(&box));
        QVERIFY(SecurityKeyBox::isOpen());
        const auto fields = [&]
        {
            QList<QLineEdit*> shown = box.findChildren<QLineEdit*>();
            shown.removeIf([](const QLineEdit* field) { return !field->isVisible(); });
            return shown;
        };

        // A key that types its line and presses Enter must not cancel.
        QCOMPARE(box.text(), QStringLiteral("Touch your security key"));
        QVERIFY(box.detail().contains(QStringLiteral("bank.example")));
        QVERIFY(!go->isVisible());
        QTest::keyClicks(box.focusWidget() ? box.focusWidget() : &box, QStringLiteral("ccccccbchvth\r"));
        QCOMPARE(finished.size(), 0);
        QVERIFY(fields().isEmpty());
        shoot(&box, QStringLiteral("key-touch"));
        box.findChild<QTimer*>()->start(0); // As if a while had gone by.
        QTRY_COMPARE(box.text(), QStringLiteral("No security key has answered yet"));
        QVERIFY(box.detail().contains(QStringLiteral("bank.example")) && box.detail().contains(QStringLiteral("another way")));
        shoot(&box, QStringLiteral("key-late"));

        box.setState({ .step = Step::Pin, .problem = QStringLiteral("That was not the right PIN."), .attempts = 2 });
        QCOMPARE(fields().size(), 1);
        QVERIFY(box.detail().contains(QStringLiteral("not the right PIN")) && box.detail().contains(QStringLiteral("2 tries")));
        QVERIFY(box.detail().contains(QStringLiteral("bank.example")));
        QVERIFY(!go->isEnabled());
        QTRY_VERIFY(fields().at(0)->hasFocus());
        QCOMPARE(fields().at(0)->echoMode(), QLineEdit::Password);
        shoot(&box, QStringLiteral("key-pin"));
        QTest::keyClicks(fields().at(0), QStringLiteral("1234\r"));
        QCOMPARE(pins.size(), 1);
        QCOMPARE(pins.at(0).at(0).toString(), QStringLiteral("1234"));
        QVERIFY(fields().at(0)->text().isEmpty());
        QTest::keyClick(&box, Qt::Key_Return); // Once is enough: the key counts every try.
        QVERIFY(!go->isEnabled());
        QCOMPARE(pins.size(), 1);

        box.setState({ .step = Step::NewPin, .minimumLength = 4 });
        QCOMPARE(fields().size(), 2);
        QTest::keyClicks(fields().at(0), QStringLiteral("123"));
        QTest::keyClicks(fields().at(1), QStringLiteral("123"));
        QVERIFY(!go->isEnabled()); // Too short.
        QTest::keyClicks(fields().at(0), QStringLiteral("45"));
        QTest::keyClicks(fields().at(1), QStringLiteral("54"));
        QVERIFY(!go->isEnabled()); // Not the same.
        fields().at(1)->clear();
        QTest::keyClicks(fields().at(1), QStringLiteral("12345"));
        shoot(&box, QStringLiteral("key-new-pin"));
        click(go);
        QCOMPARE(pins.size(), 2);

        box.setState({ .step = Step::Account, .accounts = { QStringLiteral("ann@bank.example"), QStringLiteral("<b>bob</b>\nsecond line") } });
        QVERIFY(!go->isEnabled());
        auto* list = box.findChild<QListWidget*>();
        QVERIFY(list->isVisible());
        QCOMPARE(list->item(1)->text(), QStringLiteral("<b>bob</b> second line"));
        list->setCurrentRow(1);
        shoot(&box, QStringLiteral("key-account"));
        click(go);
        QCOMPARE(accounts.size(), 1);
        QCOMPARE(accounts.at(0).at(0).toInt(), 1);

        box.setState({ .step = Step::Failed, .problem = QStringLiteral("Too many wrong PINs"), .advice = QStringLiteral("Try later."), .canRetry = true });
        QCOMPARE(box.text(), QStringLiteral("Too many wrong PINs"));
        QVERIFY(!list->isVisible() && fields().isEmpty());
        click(go);
        QCOMPARE(retries.size(), 1);
        box.setState({ .step = Step::Failed, .problem = QStringLiteral("No security key answered"), .advice = QStringLiteral("Try another way.") });
        QVERIFY(!go->isVisible());
        shoot(&box, QStringLiteral("key-failed"));
        QCOMPARE(finished.size(), 0); // Nothing so far has ended it.
        click(cancel);
        QCOMPARE(finished.size(), 1);
        QCOMPARE(finished.at(0).at(0).toInt(), 0);
    }

    void menusAndTipsFollowTheTheme()
    {
        Shell shell(true, { 1100, 700 });
        MainWindow* window = shell.window.get();
        AppTile* slack = tile(window, QStringLiteral("slack"));
        QContextMenuEvent press(QContextMenuEvent::Mouse, QPoint(20, 20), slack->mapToGlobal(QPoint(20, 20)));
        QApplication::sendEvent(slack, &press);
        QPointer<QWidget> menu = QApplication::activePopupWidget();
        QVERIFY(menu);
        // Round corners need both, and the system's shadow would be a square one.
        QVERIFY(menu->testAttribute(Qt::WA_TranslucentBackground));
        QVERIFY(menu->windowFlags().testFlags(Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint));
        QCOMPARE(menu->windowType(), Qt::Popup);
        menu->close();

        // A tile's name stands beside it and covers none of the others.
        const QWidget* tip = showTip(slack);
        QVERIFY(tip);
        const QRect item(slack->mapToGlobal(QPoint(0, 0)), slack->size());
        QCOMPARE(tip->x(), item.right() + 1 + 10);
        QVERIFY(std::abs(tip->geometry().center().y() - item.center().y()) <= 1);
        QVERIFY(tip->testAttribute(Qt::WA_TranslucentBackground));

        // Another one moves it, and a long text gets several lines.
        AppTile* mail = tile(window, QStringLiteral("app-1"));
        mail->setToolTip(QStringLiteral("A rather long explanation of what went wrong with this app. ").repeated(4));
        tip = showTip(mail);
        QVERIFY(tip);
        QVERIFY(tip->width() <= 320);
        QVERIFY(tip->height() > 60);
        QCOMPARE(tip->x(), item.right() + 1 + 10);
        QCOMPARE(static_cast<const QLabel*>(tip)->text(), mail->toolTip());
        QToolTip::hideText();
        QTest::qWait(400);
    }

    void dockShowsCollapsesAndFrees()
    {
        const auto tools = []
        {
            qsizetype count = 0;
            for (const QWidget* widget : QApplication::topLevelWidgets()) { count += widget->windowType() == Qt::Tool; }
            return count;
        };
        const qsizetype before = tools();
        Dock shell;
        DockUi* dock = shell.dock.get();
        QSignalSpy expanded(dock, &DockUi::expandedChanged);
        QCOMPARE(tools(), before); // nothing exists while the dock is off
        QVERIFY(!dock->window());
        FakePage page;
        dock->showPage(&page);
        dock->expand();
        QCOMPARE(tools(), before);

        dock->setActive(true);
        QVERIFY(dock->isExpanded());
        QCOMPARE(expanded.takeFirst().at(0).toBool(), true);
        QWidget* strip = topLevel(Strip);
        QWidget* bubble = topLevel(Bubble);
        QVERIFY(strip && bubble);
        QCOMPARE(dock->window(), bubble);
        QCOMPARE(page.window(), bubble);
        QVERIFY(page.isVisible());
        QVERIFY(strip->windowFlags().testFlags(Qt::Tool | Qt::FramelessWindowHint));
        const QRect area = QGuiApplication::primaryScreen()->availableGeometry();
        QVERIFY(area.contains(strip->geometry()));
        QVERIFY(area.contains(bubble->geometry()));
        QTRY_VERIFY(!strip->geometry().intersects(seen(bubble))); // It comes out from under the strip.
        QTRY_COMPARE(strip->findChild<DockStripView*>()->x(), 0);
        settle();
        for (const AppTile* button : strip->findChildren<AppTile*>()) // centred, and clear of the scroll bar
        {
            QCOMPARE(button->mapTo(strip, button->rect().center()).x(), strip->rect().center().x());
        }
        shoot(strip, QStringLiteral("dock-strip"));
        shoot(bubble, QStringLiteral("bubble"));

        shell.app.calls.clear();
        click(tile(strip, QStringLiteral("slack")));
        QCOMPARE(shell.app.calls, QStringList { QStringLiteral("select slack") });
        QVERIFY(dock->isExpanded());
        shell.app.calls.clear();
        click(tile(strip, QStringLiteral("slack"))); // the open app again: put it away
        QVERIFY(!dock->isExpanded());
        QVERIFY(!strip->isVisible() && !bubble->isVisible());
        QCOMPARE(expanded.takeFirst().at(0).toBool(), false);
        QWidget* handle = topLevel(Handle);
        QVERIFY(handle && handle->isVisible());
        QCOMPARE(handle->size(), QSize(18, 112));
        shoot(handle, QStringLiteral("dock-handle"));
        click(handle);
        QVERIFY(dock->isExpanded());
        QTRY_VERIFY(!handle->isVisible());                  // Not at once: the click could be the first half of a double click.

        // Alt+F4 on any of them does nothing.
        QVERIFY(!strip->close());
        QVERIFY(!bubble->close());
        QTest::keyClick(bubble, Qt::Key_Escape);
        QVERIFY(!dock->isExpanded());
        dock->expand();

        dock->setActive(false);
        QVERIFY(page.isHidden());
        QTRY_VERIFY_WITH_TIMEOUT(!page.parentWidget(), 1500); // The engine gets rid of its last picture first.
        settle();
        QCOMPARE(tools(), before);

        // A click on its way when the dock is switched off still reaches the strip, which waits to be deleted.
        dock->setActive(true);
        const QPointer<QWidget> gone = topLevel(Strip);
        dock->setActive(false);
        QVERIFY(gone);
        shell.app.calls.clear();
        tile(gone, QStringLiteral("discord"))->click();
        emit gone->findChild<DockStripView*>()->nextCornerRequested();
        QCOMPARE(shell.app.calls, QStringList());
        QVERIFY(!dock->isExpanded());
        settle();
        QVERIFY(!gone);

        // The dock dies while its closed windows still wait to be deleted.
        {
            Application app;
            std::unique_ptr<DockUi> brief(DockUi::create(app, shell.stage, nullptr));
            brief->setActive(true);
            QPointer<QWidget> waiting = topLevel(Bubble);
            brief->setActive(false);
            brief.reset();
            QVERIFY(waiting);
            QTest::keyClick(waiting, Qt::Key_Escape);
            settle();
            QVERIFY(!waiting);
        }

        dock->showPage(&page);
        dock->setActive(true);
        shell.app.hosts.clear();
        shell.dock.reset(); // destroyed while active
        QVERIFY(!page.parentWidget());
        QCOMPARE(tools(), before);
    }

    void dockButtonsAndCorner()
    {
        Dock shell;
        DockUi* dock = shell.dock.get();
        dock->setActive(true);
        QWidget* strip = topLevel(Strip);
        QWidget* bubble = topLevel(Bubble);
        const QRect area = QGuiApplication::primaryScreen()->availableGeometry();
        QVERIFY(strip->x() < area.center().x());
        click(buttonNamed(strip, QStringLiteral("Move to the next corner")));
        QCOMPARE(shell.app.snapshot.settings.dockCorner, DockCorner::BottomRight);
        QVERIFY(strip->x() > area.center().x());
        QTRY_VERIFY(seen(bubble).right() < strip->x());
        shoot(strip, QStringLiteral("dock-strip-right"));
        click(buttonNamed(strip, QStringLiteral("Move to the next corner")));
        QCOMPARE(shell.app.snapshot.settings.dockCorner, DockCorner::TopRight);
        QVERIFY(strip->y() < area.center().y());

        dock->showStatus(QStringLiteral("Couldn't reload"), Tone::Error);
        QCOMPARE(bubble->findChild<Messages*>()->text(), QStringLiteral("Couldn't reload"));
        dock->openFind();
        QVERIFY(bubble->findChild<FindBarView*>());
        shell.app.calls.clear();
        QTest::keyClick(bubble->findChild<FindBarView*>(), Qt::Key_Escape); // closes the find bar only
        QVERIFY(dock->isExpanded());

        // The editor needs the bubble.
        dock->collapse();
        dock->editService(QStringLiteral("app-1"));
        QVERIFY(dock->isExpanded());
        QPointer<ServiceDialog> dialog = bubble->findChild<ServiceDialog*>();
        QVERIFY(dialog);

        // What acts on the page is in the bubble's bar, and only there. So is the way to the full window.
        dialog->close();
        settle();
        QVERIFY(!buttonNamed(strip, QStringLiteral("Reload")));
        QVERIFY(!buttonNamed(strip, QStringLiteral("Open full window")));
        shell.app.calls.clear();
        click(buttonNamed(bubble, QStringLiteral("Reload")));
        QCOMPARE(shell.app.calls, QStringList { QStringLiteral("reload 0") });

        // "Open full window" switches the dock off from inside its own button.
        shell.app.onCall = [&](const QString& call) { if (call == QLatin1String("full")) { dock->setActive(false); } };
        click(buttonNamed(bubble, QStringLiteral("Open full window")));
        settle();
        QVERIFY(!topLevel(Strip) && !topLevel(Bubble));
    }

    void tabFollowsTheEyeInTheDock()
    {
        Dock shell;
        shell.dock->setActive(true);
        const auto walk = [](QWidget* window, QWidget* from)
        {
            window->activateWindow();
            from->setFocus();
            QStringList names;
            for (int step = 0; step < 40 && (step == 0 || window->focusWidget() != from); ++step)
            {
                QTest::keyClick(window->focusWidget(), Qt::Key_Tab);
                names.append(window->focusWidget()->accessibleName().section(QLatin1Char(':'), 0, 0));
            }
            return names;
        };
        QWidget* strip = topLevel(Strip);
        const QStringList down = walk(strip, buttonNamed(strip, QStringLiteral("Move to the next corner")));
        QCOMPARE(down, (QStringList { QStringLiteral("Gmail"), QStringLiteral("Move to the next corner") }));

        shell.dock->openFind();
        QWidget* bubble = topLevel(Bubble);
        QStringList along = walk(bubble, buttonNamed(bubble, QStringLiteral("Open full window")));
        along.removeAll(QString());
        const auto at = [&](const char* name) { return along.indexOf(QLatin1String(name)); };
        QVERIFY2(at("Zoom in") < at("Collapse") && at("Reload") < at("Zoom out") && at("Reload") >= 0, qPrintable(along.join(u'|')));
        QVERIFY2(at("Close find bar") >= 0 && at("Close find bar") < at("Reload"), qPrintable(along.join(u'|')));
    }

    void theBubbleIsAsLargeAsItWasPulled()
    {
        Dock shell;
        shell.app.snapshot.settings.bubbleSize = QSize(560, 520);
        shell.app.draw();
        shell.dock->setActive(true);
        QWidget* bubble = topLevel(Bubble);
        const QWidget* strip = topLevel(Strip);
        QTRY_COMPARE(seen(bubble).x(), strip->x() + strip->width());
        QSize told;
        connect(shell.dock.get(), &DockUi::bubbleResized, this, [&](const QSize& size) { told = size; });
        const QPoint grip(bubble->width() - 1, bubble->height() / 2);
        const QPoint far(QGuiApplication::primaryScreen()->availableGeometry().right() - bubble->x(), grip.y());
        QTest::mousePress(bubble->windowHandle(), Qt::LeftButton, {}, grip);
        QTest::mouseMove(bubble->windowHandle(), far);
        QTest::mouseRelease(bubble->windowHandle(), Qt::LeftButton, {}, far);
        const QSize pulled = seen(bubble).size();
        QVERIFY(pulled.width() > 560);
        QCOMPARE(told, pulled);
        shell.app.snapshot.settings.bubbleSize = told;
        shell.app.draw();
        QTest::qWait(50);
        QCOMPARE(seen(bubble).size(), pulled);              // And doesn't jump back a little.
    }

    /** At the height a new installation has, no app that comes with the program is hidden behind an arrow. */
    void theStripShowsEveryBuiltInApp()
    {
        Dock shell(preview::mockup());
        QCOMPARE(shell.app.snapshot.settings.dockHeight, Settings().dockHeight);
        shell.dock->setActive(true);
        QWidget* strip = topLevel(Strip);
        QVERIFY(atRest(strip));
        QCOMPARE(railOrder(strip).size(), 7);
        const QRect corner = buttonNamed(strip, QStringLiteral("Move to the next corner"))->geometry();
        for (const QString& id : railOrder(strip))
        {
            const AppTile* one = tile(strip, id);
            QCOMPARE(one->visibleRegion().boundingRect(), one->rect());
            QVERIFY(one->mapTo(strip, QPoint(0, one->height())).y() < corner.top());
        }
        QVERIFY(!buttonNamed(strip, rail::moreApps(0)) && !buttonNamed(strip, rail::moreApps(3)));
    }

    void theDockIsOneShapeAndMovesIn()
    {
        Dock shell;
        shell.app.snapshot.settings.dockHeight = 420;
        shell.app.snapshot.settings.bubbleSize = QSize(560, 520);
        shell.app.draw();
        DockUi* dock = shell.dock.get();
        dock->setActive(true);
        QWidget* strip = topLevel(Strip);
        QWidget* bubble = topLevel(Bubble);
        auto* view = strip->findChild<DockStripView*>();
        QVERIFY(view);
        auto* bar = bubble->findChild<BubbleBarView*>();
        QVERIFY(bar);
        // The windows stand still, what is in them comes.
        const QRect stripWindow = strip->geometry();
        const QRect bubbleWindow = bubble->geometry();
        QCOMPARE(strip->x(), QGuiApplication::primaryScreen()->availableGeometry().x());
        QVERIFY(view->x() < 0 && seen(bubble).x() < strip->x() + strip->width());
        const int barBefore = bar->x();
        QTRY_COMPARE(view->x(), 0);
        QTRY_COMPARE(seen(bubble).x(), strip->x() + strip->width());
        QVERIFY(bar->x() > barBefore);
        QCOMPARE(bar->mapToGlobal(QPoint()).x(), seen(bubble).x());
        QCOMPARE(seen(bubble).size(), QSize(560, 520));
        QCOMPARE(strip->geometry(), stripWindow);
        QCOMPARE(bubble->geometry(), bubbleWindow);
        // Its corners are round, but not the one that touches the strip.
        const auto shows = [&](const QPoint& global) { return bubble->mask().contains(bubble->mapFromGlobal(global)); };
        QVERIFY(!shows(seen(bubble).topLeft()));
        QVERIFY(!shows(seen(bubble).topRight()) && !shows(seen(bubble).bottomRight()));
        QVERIFY(shows(seen(bubble).bottomLeft()));
        // Clicks on the bar reach it: only its uppermost pixels are for pulling.
        QAbstractButton* reload = buttonNamed(bubble, QStringLiteral("Reload"));
        QCOMPARE(bubble->childAt(reload->mapTo(bubble, reload->rect().center())), reload);
        QCOMPARE(bubble->childAt(reload->mapTo(bubble, QPoint(4, 0))), reload);

        // The next corner, on the other side: both come again, from there.
        click(buttonNamed(strip, QStringLiteral("Move to the next corner")));
        QVERIFY(view->x() > 0);
        QTRY_COMPARE(view->x(), 0);
        QTRY_COMPARE(seen(bubble).right() + 1, strip->x());
        QVERIFY(shows(seen(bubble).bottomRight()));
        QVERIFY(!shows(seen(bubble).topLeft()));

        motion::setReduced(true);
        dock->collapse();
        dock->expand();
        QCOMPARE(view->x(), 0);
        QCOMPARE(seen(bubble).right() + 1, strip->x());
        motion::setReduced(false);
    }

    void aClickOnTheStripLeavesTheKeyboardWithThePage()
    {
        Dock shell;
        shell.dock->setActive(true);
        QWidget* strip = topLevel(Strip);
        QWidget* bubble = topLevel(Bubble);
        QAbstractButton* corner = buttonNamed(strip, QStringLiteral("Move to the next corner"));
        QVERIFY(corner);
        QVERIFY(strip->testAttribute(Qt::WA_AlwaysShowToolTips)); // Its signs have no words, and it is never the active window.
        QVERIFY(bubble->testAttribute(Qt::WA_AlwaysShowToolTips)); // Neither is this one before somebody clicks into it.

        QCOMPARE(QApplication::focusWidget(), nullptr);     // Opening took nothing.
        bubble->activateWindow();
        QTRY_VERIFY(bubble->isActiveWindow());
        QVERIFY(strip->windowHandle()->flags().testFlag(Qt::WindowDoesNotAcceptFocus));
        const DockCorner before = shell.app.snapshot.settings.dockCorner;
        click(corner);
        QVERIFY(shell.app.snapshot.settings.dockCorner != before);
        QVERIFY(bubble->isActiveWindow());
        QVERIFY(shell.stage.keysGiven.isEmpty());
    }

    void bubbleResizesFromItsFreeEdges()
    {
        Dock shell;
        shell.app.snapshot.settings.bubbleSize = QSize(560, 520);
        shell.app.draw();
        DockUi* dock = shell.dock.get();
        dock->setActive(true);
        QWidget* bubble = topLevel(Bubble);
        QTRY_COMPARE(seen(bubble).x(), topLevel(Strip)->geometry().right() + 1);
        const QRect before = bubble->geometry();
        QSignalSpy resized(dock, &DockUi::bubbleResized);
        // Bottom left dock: the right and the top edge move, the other two stay.
        const QPoint edge(bubble->width() - 2, bubble->height() / 2);
        QTest::mousePress(bubble, Qt::LeftButton, {}, edge);
        QTest::mouseMove(bubble, edge + QPoint(30, 0));
        shell.app.draw(); // a title change in the middle of the drag must not snap it back
        QVERIFY(bubble->width() > before.width());
        QCOMPARE(resized.size(), 0);
        QTest::mouseRelease(bubble, Qt::LeftButton, {}, QPoint(bubble->width() - 2, edge.y()));
        QCOMPARE(resized.size(), 1);
        QCOMPARE(resized.first().at(0).toSize(), seen(bubble).size());
        QCOMPARE(bubble->geometry().bottomLeft(), before.bottomLeft());

        // At the top a grip lies over the bar and passes on what happens in it, the shape of the pointer included.
        const QPoint top(bubble->width() / 2, 2);
        QWidget* grip = bubble->childAt(top);
        QVERIFY(grip);
        const QPoint inGrip = grip->mapFrom(bubble, top);
        QMouseEvent hover(QEvent::MouseMove, inGrip, grip->mapToGlobal(inGrip), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(grip, &hover);              // QTest would move the real pointer, which not every system allows.
        QCOMPARE(bubble->cursor().shape(), Qt::SizeVerCursor);
        const int height = bubble->height();
        QTest::mousePress(grip, Qt::LeftButton, {}, inGrip);
        QTest::mouseMove(grip, inGrip - QPoint(0, 24));
        QTest::mouseRelease(grip, Qt::LeftButton, {}, inGrip);
        QVERIFY(bubble->height() > height);
        QCOMPARE(bubble->geometry().bottomLeft(), before.bottomLeft());
        QCOMPARE(resized.size(), 2);

        const QSize now = bubble->size();
        QTest::mousePress(bubble, Qt::LeftButton, {}, QPoint(0, bubble->height() / 2)); // the anchored side
        QTest::mouseMove(bubble, QPoint(50, bubble->height() / 2));
        QTest::mouseRelease(bubble, Qt::LeftButton, {}, QPoint(50, bubble->height() / 2));
        QCOMPARE(bubble->size(), now);
        QCOMPARE(resized.size(), 2);
    }

    void dockStaysUntilItIsPutAway()
    {
        Dock shell;
        DockUi* dock = shell.dock.get();
        FakePage page;
        dock->showPage(&page);
        dock->setActive(true);
        QWidget* bubble = topLevel(Bubble);
        bubble->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(bubble));
        QWidget other; // one of our own windows
        other.show();
        other.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&other));
        QTest::qWait(250);
        QVERIFY(dock->isExpanded());
        other.hide();

        // Another program comes to the front: a file dialog of the browser's process, or whatever the user clicked. Then
        // no window here has the focus, as when one that had it is destroyed.
        {
            QWindow stranger;
            stranger.show();
            stranger.requestActivate();
            QTRY_COMPARE(QGuiApplication::focusWindow(), &stranger);
        }
        QTRY_VERIFY(!QGuiApplication::focusWindow());
        emit qGuiApp->focusWindowChanged(nullptr);
        QTest::qWait(400);
        QVERIFY(dock->isExpanded());
        QVERIFY(topLevel(Strip)->isVisible());

        // Escape in the page is the page's: it closes a menu there. Anywhere else it puts the dock away.
        bubble->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(bubble));
        page.setFocus();
        QTRY_VERIFY(page.hasFocus());
        QTest::keyClick(&page, Qt::Key_Escape);
        QVERIFY(dock->isExpanded());
        QAbstractButton* reload = buttonNamed(bubble, QStringLiteral("Reload"));
        reload->setFocus();
        QTest::keyClick(reload, Qt::Key_Escape);
        QVERIFY(!dock->isExpanded());
        dock->showPage(nullptr);
    }

    void popupOwnsItsView()
    {
        bool destroyed = false;
        auto view = std::make_unique<FakeView>(&destroyed);
        FakeView* raw = view.get();
        QPointer<PopupWindow> popup = new PopupWindow(std::move(view), QStringLiteral("Gmail"), QIcon(), QRect(40, 60, 500, 400));
        QSignalSpy closed(popup, &PopupWindow::closed);
        QCOMPARE(popup->view(), raw);
        // Without an address our own words come first, whatever the page writes into the title.
        QCOMPARE(popup->windowTitle(), QStringLiteral("No address, opened by Gmail"));
        raw->setTitle(QStringLiteral("accounts.google.com — Sign in - Google Accounts"));
        QCOMPARE(popup->windowTitle(), QStringLiteral("No address, opened by Gmail — accounts.google.com — Sign in - Google Accounts"));
        raw->load(QUrl(QStringLiteral("about:blank")));
        QVERIFY(popup->windowTitle().startsWith(QStringLiteral("No address, opened by Gmail — ")));
        raw->load(QUrl(QStringLiteral("https://accounts.google.com/signin?x=1")));
        raw->setTitle(QStringLiteral("Sign in\u202E - paypal.com"));
        QCOMPARE(popup->windowTitle(), QStringLiteral("accounts.google.com — Sign in - paypal.com — Gmail"));
        raw->load(QUrl(QStringLiteral("http://login.example/")));
        QVERIFY(popup->windowTitle().startsWith(QStringLiteral("Not secure: login.example — ")));
        raw->load(QUrl(QStringLiteral("https://") + QStringLiteral("accounts.google.com.").repeated(4) + QStringLiteral("evil.example/")));
        QVERIFY(popup->windowTitle().section(QStringLiteral(" — "), 0, 0).endsWith(QStringLiteral("evil.example")));
        popup->show();
        QVERIFY(QTest::qWaitForWindowExposed(popup));
        shoot(popup, QStringLiteral("popup"));
        popup->close();
        QCOMPARE(closed.size(), 1);
        settle();
        QVERIFY(!popup);
        QVERIFY(destroyed);
        QCOMPARE(closed.size(), 1);

        // Deleted by its owner, and closed because the page crashed.
        destroyed = false;
        popup = new PopupWindow(std::make_unique<FakeView>(&destroyed), QStringLiteral("Gmail"), QIcon(), QRect(0, 0, 400, 400));
        QSignalSpy closedByDelete(popup, &PopupWindow::closed);
        delete popup;
        QVERIFY(destroyed);
        QCOMPARE(closedByDelete.size(), 1);
        destroyed = false;
        popup = new PopupWindow(std::make_unique<FakeView>(&destroyed), QStringLiteral("Gmail"), QIcon(), QRect(0, 0, 400, 400));
        popup->show();
        emit popup->view()->rendererGone(QStringLiteral("crashed"));
        settle();
        QVERIFY(!popup);
        QVERIFY(destroyed);
    }

    void iconsAreBoundedAndConfined()
    {
        QTemporaryDir folder;
        QVERIFY(QDir(folder.path()).mkdir(QStringLiteral("icons")));
        const QString icons = folder.filePath(QStringLiteral("icons"));
        QImage image(300, 100, QImage::Format_RGB32);
        image.fill(Qt::magenta);
        QVERIFY(image.save(icons + QStringLiteral("/mine.png")));
        QVERIFY(image.save(folder.filePath(QStringLiteral("outside.png"))));

        Service service;
        service.name = QStringLiteral("Zed");
        const auto centre = [&](const QString& icon)
        {
            service.icon = icon;
            const QImage drawn = serviceIcon(service, icons).pixmap(QSize(32, 32), 1.0).toImage();
            return drawn.isNull() ? QColor() : drawn.pixelColor(5, 16);
        };
        QCOMPARE(centre(QStringLiteral("mine.png")), QColor(Qt::magenta));
        for (const QString& bad : { QStringLiteral("../outside.png"), folder.filePath(QStringLiteral("outside.png")),
                                    QStringLiteral("gone.png"), QStringLiteral("builtin:../icon"), QString() })
        {
            const QColor color = centre(bad); // a letter tile, not that picture and not nothing
            QVERIFY2(color.isValid() && color.alpha() == 255 && color != QColor(Qt::magenta), qPrintable(bad));
        }
        QVERIFY(centre(QStringLiteral("builtin:gmail")).isValid());

        // Own apps without a picture: a letter from the name, a colour from the address. The globe is for the choice in the form.
        const auto drawn = [&](const QString& name, const QString& address, bool builtIn = false)
        {
            Service app;
            app.name = name;
            app.url = QUrl(address);
            app.icon = QStringLiteral("builtin:globe");
            app.builtIn = builtIn;
            return serviceIcon(app, icons).pixmap(QSize(32, 32), 1.0).toImage();
        };
        const QImage wiki = drawn(QStringLiteral("Wiki"), QStringLiteral("https://wiki.example/"));
        const QImage board = drawn(QStringLiteral("Board"), QStringLiteral("https://wiki.example/"));
        const QImage other = drawn(QStringLiteral("Wiki"), QStringLiteral("https://other.example/"));
        const QImage globe = drawn(QStringLiteral("Wiki"), QString());
        QVERIFY(wiki != board);
        QCOMPARE(wiki.pixelColor(5, 16), board.pixelColor(5, 16)); // A new name keeps the colour.
        QVERIFY(wiki.pixelColor(5, 16) != other.pixelColor(5, 16));
        QVERIFY(globe != wiki && globe != other);
        QCOMPARE(drawn(QStringLiteral("Board"), QStringLiteral("https://wiki.example/"), true), globe);

        // Not a picture, whatever it is called.
        QFile fake(icons + QStringLiteral("/fake.png"));
        QVERIFY(fake.open(QIODevice::WriteOnly));
        fake.write("%PDF-1.7 not a picture");
        fake.close();
        QVERIFY(loadPicture(fake.fileName(), 32).isNull());
        QVERIFY(QPixmapCache::cacheLimit() <= 10240);
    }
};

QTEST_MAIN(TestUiDialogs)
#include "tst_ui_dialogs.moc"
