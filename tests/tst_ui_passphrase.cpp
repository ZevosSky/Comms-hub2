/**
 * @file tst_ui_passphrase.cpp
 * @brief The group "Sign-ins on this disk" in the settings and the box that asks for a passphrase, in every theme.
 *
 * What the settings say about each state is in tst_ui_model.cpp, and that the box leads to the right thing in tst_app_vault.cpp.
 */
#include "ui_driver.h"

#include "boxes/Box.h"
#include "ui/Words.h"
#include "ui/controls/Rows.h"
#include "ui/dialogs/PassphraseBox.h"

#include <QAccessible>
#include <QClipboard>
#include <QInputMethodEvent>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTimer>

using namespace driver;
using namespace Qt::StringLiterals;
using Step = PassphraseStep;

class TestUiPassphrase : public QObject
{
    Q_OBJECT

private:
    std::unique_ptr<ThemeHost> m_host;
    double m_scale = 1.0;

    static QList<QLineEdit*> fieldsOf(const Box& box) { return box.findChildren<QLineEdit*>(); }
    static QPushButton* go(const Box& box) { return box.buttons().constLast(); }

    /** As a keyboard with other letters does it. QTest knows only ASCII. */
    static void type(QLineEdit* field, const QString& text)
    {
        for (const QChar letter : text)
        {
            for (const QEvent::Type event : { QEvent::KeyPress, QEvent::KeyRelease })
            {
                QKeyEvent key(event, Qt::Key_unknown, Qt::NoModifier, letter);
                QApplication::sendEvent(field, &key);
            }
        }
    }

    /** Nothing that is written in it is cut off, and nothing lies on anything else. */
    static void expectRoom(const QWidget& window)
    {
        for (const QWidget* one : window.findChildren<QWidget*>())
        {
            if (!one->isVisible() || one->size().isEmpty()) { continue; }
            const QRect place(one->mapTo(&window, QPoint(0, 0)), one->size());
            QVERIFY2(window.rect().contains(place), qPrintable(one->objectName() + QLatin1StringView(one->metaObject()->className())));
            const bool isText = qobject_cast<const QPushButton*>(one) || qobject_cast<const QCheckBox*>(one);
            if (isText) { QVERIFY2(one->width() >= one->minimumSizeHint().width(), qPrintable(one->accessibleName())); }
        }
    }

private slots:
    void initTestCase_data() { eachTheme(); }
    void initTestCase() { m_host = std::make_unique<ThemeHost>([this] { return m_scale; }); }
    void init()
    {
        QFETCH_GLOBAL(QString, theme);
        m_scale = 1.0;
        wear(theme);
    }
    void cleanup() { expectNoWindows(); }
    void cleanupTestCase() { m_host.reset(); }

    void aNewOneIsTypedTwice()
    {
        PassphraseBox box(Step::Set, nullptr);
        QSignalSpy entered(&box, &PassphraseBox::entered);
        QSignalSpy finished(&box, &Box::finished);
        box.show();
        QVERIFY(QTest::qWaitForWindowActive(&box));
        const QList<QLineEdit*> fields = fieldsOf(box);
        QCOMPARE(fields.size(), 2);
        QTRY_VERIFY(fields.at(0)->hasFocus());
        for (const QLineEdit* field : fields) { QCOMPARE(field->echoMode(), QLineEdit::Password); }
        QVERIFY(shows<QLabel>(&box, u"At least 8 characters."_s));
        QVERIFY(box.detail().contains(u"Nobody can recover it"_s));

        QTest::keyClicks(fields.at(0), u"1234567"_s);
        QTest::keyClicks(fields.at(1), u"1234567"_s);
        QVERIFY(!go(box)->isEnabled());                     // Too short.
        QTest::keyClick(fields.at(1), Qt::Key_Return);
        QCOMPARE(entered.size(), 0);
        QCOMPARE(finished.size(), 0);                       // Nor does Enter cancel.
        QTest::keyClicks(fields.at(0), u"8"_s);
        QVERIFY(!shows<QLabel>(&box, u"not the same"_s));   // On its way there.
        QTest::keyClicks(fields.at(1), u"9"_s);
        QVERIFY(shows<QLabel>(&box, u"The two are not the same."_s));
        QCOMPARE(fields.at(1)->accessibleDescription(), u"The two are not the same."_s);
        QVERIFY(!go(box)->isEnabled());
        QTest::keyClick(fields.at(1), Qt::Key_Backspace);
        QTest::keyClicks(fields.at(1), u"8"_s);
        QVERIFY(go(box)->isEnabled());
        QTest::keyClick(fields.at(1), Qt::Key_Return);
        QCOMPARE(entered.size(), 1);
        QCOMPARE(entered.at(0).at(0).toString(), QString());
        QCOMPARE(entered.at(0).at(1).toString(), u"12345678"_s);

        // While it is being written nothing is taken back, and nothing comes twice.
        QVERIFY(box.isVisible() && !go(box)->isEnabled() && !box.buttons().constFirst()->isEnabled() && !fields.at(0)->isEnabled());
        QTest::keyClick(&box, Qt::Key_Return);
        QTest::keyClick(&box, Qt::Key_Escape);
        box.close();
        QVERIFY(box.isVisible());
        QCOMPARE(entered.size(), 1);
        box.refuse(u"That did not work. Everything is as it was."_s);
        QVERIFY(shows<QLabel>(&box, u"Everything is as it was."_s));
        QVERIFY(go(box)->isEnabled() && fields.at(0)->isEnabled());
        QTest::keyClick(&box, Qt::Key_Return);
        QCOMPARE(entered.size(), 2);
        box.succeed();
        QCOMPARE(finished.size(), 1);
        QCOMPARE(finished.at(0).at(0).toInt(), 1);
        QVERIFY(!box.isVisible());
    }

    void cancelChangesNothing()
    {
        for (const Step step : { Step::Set, Step::Change, Step::Remove })
        {
            PassphraseBox box(step, nullptr);
            QSignalSpy entered(&box, &PassphraseBox::entered);
            QSignalSpy finished(&box, &Box::finished);
            box.show();
            QVERIFY(QTest::qWaitForWindowActive(&box));
            for (QLineEdit* field : fieldsOf(box)) { field->setText(u"a passphrase"_s); }
            QTest::keyClick(&box, Qt::Key_Escape);
            QCOMPARE(finished.size(), 1);
            QCOMPARE(finished.at(0).at(0).toInt(), 0);
            QCOMPARE(entered.size(), 0);
        }
    }

    void changingAsksForTheOldOne()
    {
        PassphraseBox box(Step::Change, nullptr);
        QSignalSpy entered(&box, &PassphraseBox::entered);
        box.show();
        QVERIFY(QTest::qWaitForWindowActive(&box));
        const QList<QLineEdit*> fields = fieldsOf(box);
        QCOMPARE(fields.size(), 3);
        QStringList names;
        for (const QLineEdit* field : fields) { names.append(field->accessibleName()); }
        QCOMPARE(names, (QStringList { u"Old passphrase"_s, u"New passphrase"_s, u"New passphrase once more"_s }));
        fields.at(1)->setText(u"the new one"_s);
        fields.at(2)->setText(u"the new one"_s);
        QVERIFY(!go(box)->isEnabled());
        fields.at(0)->setText(u"old"_s);                    // From a time with other rules, perhaps.
        QVERIFY(go(box)->isEnabled());
        click(go(box));
        QCOMPARE(entered.size(), 1);
        QCOMPARE(entered.at(0).at(0).toString(), u"old"_s);
        QCOMPARE(entered.at(0).at(1).toString(), u"the new one"_s);
        box.refuse(u"That is not the old passphrase."_s);
        QTRY_VERIFY(fields.at(0)->hasFocus());
        QCOMPARE(fields.at(0)->selectedText().size(), 3);
        QCOMPARE(fields.at(1)->text(), u"the new one"_s);
        box.succeed();
    }

    /** Caps Lock, another layout: one sees what was typed, and goes on from there. */
    void aWrongOneCanBeLookedAt()
    {
        PassphraseBox box(Step::Unlock, nullptr);
        QSignalSpy entered(&box, &PassphraseBox::entered);
        QSignalSpy finished(&box, &Box::finished);
        QSignalSpy forgotten(&box, &PassphraseBox::forgotten);
        box.show();
        QVERIFY(QTest::qWaitForWindowActive(&box));
        QLineEdit* const field = fieldsOf(box).at(0);
        QVERIFY(!go(box)->isEnabled());
        type(field, u"пароль"_s);                           // "password" in Russian, or what a Russian layout makes of other keys.
        QTest::keyClick(field, Qt::Key_Return);
        QCOMPARE(entered.at(0).at(0).toString(), u"пароль"_s);
        QVERIFY(box.buttons().constFirst()->isEnabled());   // Whoever wants to quit does not wait.
        QVERIFY(!box.buttons().at(1)->isEnabled());
        box.refuse(u"That is not the passphrase."_s);
        QVERIFY(shows<QLabel>(&box, u"That is not the passphrase."_s));
        QCOMPARE(field->accessibleDescription(), u"That is not the passphrase."_s);
        auto* const show = box.findChild<QCheckBox*>();
        QCOMPARE(show->text(), u"Show what I type"_s);
        click(show);
        QCOMPARE(field->echoMode(), QLineEdit::Normal);
        QCOMPARE(field->text(), u"пароль"_s);
        // Now an input method works in it, too.
        QVERIFY(field->testAttribute(Qt::WA_InputMethodEnabled));
        QVERIFY(field->inputMethodHints().testFlag(Qt::ImhSensitiveData));
        field->setFocus();
        field->selectAll();
        QInputMethodEvent composed;
        composed.setCommitString(u"密码"_s);
        QApplication::sendEvent(field, &composed);
        QCOMPARE(field->text(), u"密码"_s);
        QVERIFY(!shows<QLabel>(&box, u"That is not the passphrase."_s));
        click(box.buttons().at(1));
        QCOMPARE(forgotten.size(), 1);
        QVERIFY(box.isVisible() && finished.isEmpty());     // First the user is asked what then.
        QTest::keyClick(&box, Qt::Key_Escape);
        QCOMPARE(finished.size(), 1);
        QCOMPARE(finished.at(0).at(0).toInt(), 0);
    }

    /** From a password manager, with the end of its line; and as long as anybody likes. */
    void whatIsPastedCounts()
    {
        for (const QString& text : { u"from a manager"_s, QString(20'000, u'x'), u" with spaces around "_s, u"😀😀😀😀😀😀😀😀"_s })
        {
            PassphraseBox box(Step::Set, nullptr);
            QSignalSpy entered(&box, &PassphraseBox::entered);
            box.show();
            QVERIFY(QTest::qWaitForWindowActive(&box));
            QGuiApplication::clipboard()->setText(text + u'\n');
            fieldsOf(box).at(0)->paste();
            fieldsOf(box).at(1)->setText(text);
            QVERIFY(go(box)->isEnabled());
            click(go(box));
            QCOMPARE(entered.at(0).at(1).toString(), text);
            box.succeed();
        }
        PassphraseBox seven(Step::Set, nullptr);
        for (QLineEdit* field : fieldsOf(seven)) { field->setText(u"😀😀😀😀😀😀😀"_s); }
        QVERIFY(!go(seven)->isEnabled());                   // Seven characters, though they are fourteen for the computer.
    }

    void everythingWithTheKeyboard()
    {
        PassphraseBox box(Step::Unlock, nullptr);
        box.show();
        QVERIFY(QTest::qWaitForWindowActive(&box));
        QTRY_VERIFY(fieldsOf(box).at(0)->hasFocus());
        QTest::keyClicks(box.focusWidget(), u"a passphrase"_s);
        QStringList way;
        for (int i = 0; i < 5; ++i)
        {
            QTest::keyClick(box.focusWidget(), Qt::Key_Tab);
            const QWidget* now = box.focusWidget();
            way.append(now->accessibleName().isEmpty() ? now->property("text").toString() : now->accessibleName());
        }
        QCOMPARE(way, (QStringList { u"Show what I type"_s, u"Quit"_s, u"Forgotten?"_s, u"Unlock"_s, u"Passphrase"_s }));
        // For who hears it: a box with a name, and fields with one.
        QAccessibleInterface* const seen = QAccessible::queryAccessibleInterface(&box);
        QCOMPARE(seen->text(QAccessible::Name), u"Unlock Comms Hub"_s);
        QCOMPARE(QAccessible::queryAccessibleInterface(fieldsOf(box).at(0))->text(QAccessible::Name), u"Passphrase"_s);
        QVERIFY(QAccessible::queryAccessibleInterface(fieldsOf(box).at(0))->state().passwordEdit);
        box.reject();
    }

    /** The choice moves when the key has moved, and not when the box is cancelled. */
    void theChoiceWaitsForTheKey()
    {
        Shell shell;
        MainWindow* const window = shell.window.get();
        const auto option = [&](const QString& name) { return buttonNamed<QRadioButton>(row(window, u"settings.openedWith"_s), name); };
        const auto choose = [&](const QString& name)
        {
            if (!option(name)) { click(row(window, u"settings.openedWith"_s)->findChild<ShellButton*>()); settle(); atRest(window); }
            click(option(name));
        };
        for (int i = 1; i <= 2; ++i)                        // Cancelled once, it can be chosen again.
        {
            shell.app.calls.clear();
            choose(u"Passphrase"_s);
            QCOMPARE(shell.app.calls, QStringList { u"passphrase %1"_s.arg(int(Step::Set)) });
            settle();
            QVERIFY(atRest(window));
            const auto radios = row(window, u"settings.openedWith"_s)->findChildren<QRadioButton*>();
            QCOMPARE(radios.size(), 2);
            QVERIFY(radios.at(0)->isChecked() && !radios.at(1)->isChecked());
        }
        QVERIFY(!row(window, u"settings.passphrase"_s));
        shell.app.snapshot.protection.key = DiskProtection::Key::Passphrase;
        shell.app.draw();
        settle();
        QVERIFY(atRest(window));
        const auto radios = row(window, u"settings.openedWith"_s)->findChildren<QRadioButton*>();
        QVERIFY(!radios.at(0)->isChecked() && radios.at(1)->isChecked());
        shell.app.calls.clear();
        click(buttonNamed(window, u"Change passphrase"_s));
        QCOMPARE(shell.app.calls, QStringList { u"passphrase %1"_s.arg(int(Step::Change)) });
    }

    void thereIsRoomForAllOfIt()
    {
        for (const double scale : { 1.0, 1.5, 2.0 })
        {
            m_scale = scale;
            wear(ThemeHost::instance().themeId() == u"type"_s ? u"soft"_s : u"type"_s);
            QFETCH_GLOBAL(QString, theme);
            wear(theme);
            for (const Step step : { Step::Set, Step::Change, Step::Remove, Step::Unlock })
            {
                PassphraseBox box(step, nullptr);
                box.show();
                QVERIFY(QTest::qWaitForWindowExposed(&box));
                expectRoom(box);
                const QSize before = box.size();
                box.refuse(u"That is not the passphrase."_s);
                settle();
                QCOMPARE(box.size(), before);               // Nothing jumps under the fingers.
                expectRoom(box);
                box.done(0);
            }
        }
    }

    void pictures_data()
    {
        QTest::addColumn<bool>("dark");
        QTest::addColumn<double>("scale");
        QTest::newRow("dark") << true << 1.0;
        QTest::newRow("light") << false << 1.0;
        QTest::newRow("dark-150") << true << 1.5;
        QTest::newRow("light-150") << false << 1.5;
        QTest::newRow("light-200") << false << 2.0;
    }

    void pictures()
    {
        if (qEnvironmentVariableIsEmpty("COMMSHUB_SHOTS")) { QSKIP("COMMSHUB_SHOTS is not set."); }
        QFETCH_GLOBAL(QString, theme);
        QFETCH(bool, dark);
        QFETCH(double, scale);
        m_scale = scale;
        wear(theme, dark ? Appearance::Light : Appearance::Dark); // Another one first, or the size stays.
        wear(theme, dark ? Appearance::Dark : Appearance::Light);
        const QString folder = theme + u'-' + QString::fromLatin1(QTest::currentDataTag());
        QVERIFY(QDir(qEnvironmentVariable("COMMSHUB_SHOTS")).mkpath(folder));
        const auto save = [&](QWidget* widget, const QString& name) { shoot(widget, folder + u'/' + name); };

        using State = DiskProtection::State;
        using Key = DiskProtection::Key;
        using Obstacle = DiskProtection::Obstacle;
        const QStringList names { u"Slack"_s, u"Microsoft Teams"_s, u"Google Calendar"_s, u"My own mail"_s };
        const std::initializer_list<std::pair<const char16_t*, DiskProtection>> states {
            { u"off", { .state = State::Off } },
            { u"off-on-trial", { .state = State::Off, .isOnTrial = true } },
            { u"turning-on", { .state = State::Off, .isChanging = true, .doing = DiskProtection::Doing::SavesKey } },
            { u"no-package-asked", { .state = State::Off, .hindrance = words::obstacle(Obstacle::NoPackage, {}) + u' ' + words::whatHelps(Obstacle::NoPackage, true) } },
            { u"not-decrypted", { .state = State::Encrypted, .key = Key::Keyring, .hindrance = words::notReadable({ u"Gmail"_s, u"Google Calendar"_s, u"Google Tasks"_s }, false) } },
            { u"on-trial", { .state = State::Encrypted, .key = Key::Keyring, .isOnTrial = true } },
            { u"leaving", { .state = State::Encrypted, .key = Key::Keyring, .isChanging = true, .isLeaving = true } },
            { u"keyring", { .state = State::Encrypted, .key = Key::Keyring } },
            { u"keyring-open", { .state = State::Encrypted, .key = Key::OpenKeyring, .hasTraces = true } },
            { u"file", { .state = State::Encrypted, .key = Key::File } },
            { u"file-for-now", { .state = State::Encrypted, .key = Key::FileForNow } },
            { u"passphrase", { .state = State::Encrypted, .key = Key::Passphrase } },
            { u"changing", { .state = State::Encrypted, .key = Key::Passphrase, .isChanging = true, .doing = DiskProtection::Doing::ChangesPassphrase } },
            { u"busy", { .state = State::Encrypted, .key = Key::Keyring, .waiting = names, .left = { u"Gmail"_s }, .neededBytes = qint64(3435973836), .hasTraces = true } },
            { u"windows", { .state = State::WhileAsleep, .key = Key::Account } },
            { u"windows-busy", { .state = State::WhileAsleep, .key = Key::Account, .left = { u"Gmail"_s }, .neededBytes = qint64(3435973836),
                                 .atQuit = names, .unreadable = { u"Discord"_s } } },
            { u"no-package", { .state = State::NoMount, .obstacle = Obstacle::NoPackage } },
            { u"refused", { .state = State::NoMount, .obstacle = Obstacle::Refused, .detail = u"fusermount3: mount failed: Operation not permitted"_s } },
            { u"no-key-place", { .state = State::NoKeyPlace } },
            { u"next-time", { .state = State::NextTime } },
        };
        // Beside the page, and over it in a small window.
        for (const bool isSmall : { false, true })
        {
            HubSnapshot snapshot = preview::mockup();
            Shell shell(true, isSmall ? QSize(480, 700) : QSize(int(1400 * std::min(scale, 1.35)), 900), snapshot);
            MainWindow* const window = shell.window.get();
            FakePage page;
            window->showPage(&page);
            QTest::qWait(400);
            if (!window->isSidebarOpen()) { window->toggleSidebar(); QTest::qWait(400); }
            QVERIFY(window->isSidebarOpen());
            for (const auto& [name, protection] : states)
            {
                shell.app.snapshot.protection = protection;
                shell.app.draw();
                settle();
                QVERIFY(atRest(window));
                QWidget* const group = row(window, u"settings.encrypt"_s);
                QVERIFY(group);
                QScrollArea* area = nullptr;
                for (QWidget* parent = group; !area; parent = parent->parentWidget()) { area = qobject_cast<QScrollArea*>(parent); }
                area->verticalScrollBar()->setValue(group->mapTo(area->widget(), QPoint(0, 0)).y() - 90);
                save(isSmall ? window : area->parentWidget(), (isSmall ? u"small-"_s : u"settings-"_s) + QString::fromUtf16(name));
            }
            if (window->isSidebarOpen()) { window->toggleSidebar(); QTest::qWait(400); }
            window->showStatus(words::folderHadStoppedBriefly(), Tone::Error, {});
            save(window, isSmall ? u"small-had-stopped"_s : u"window-had-stopped"_s);
            window->showPage(nullptr);
        }

        const std::initializer_list<std::pair<const char16_t*, Step>> steps { { u"set", Step::Set }, { u"change", Step::Change }, { u"remove", Step::Remove }, { u"unlock", Step::Unlock } };
        for (const auto& [name, step] : steps)
        {
            PassphraseBox box(step, nullptr);
            box.show();
            const QString file = u"box-"_s + QString::fromUtf16(name);
            save(&box, file);
            for (QLineEdit* field : fieldsOf(box)) { field->setText(u"correct horse"_s); }
            if (step == Step::Set || step == Step::Change)
            {
                fieldsOf(box).constLast()->setText(u"correct house"_s);
                save(&box, file + u"-not-the-same"_s);
                fieldsOf(box).constLast()->setText(u"correct horse"_s);
            }
            box.findChild<QCheckBox*>()->setChecked(true);
            go(box)->click();
            save(&box, file + u"-meanwhile"_s);
            box.refuse(step == Step::Set ? u"That did not work. Everything is as it was."_s : step == Step::Change ? u"That is not the old passphrase."_s : u"That is not the passphrase."_s);
            save(&box, file + u"-wrong"_s);
            box.done(0);
        }
        // On an app's page, and where the box stands over a narrow window.
        Shell narrow(false, { 480, 640 }, preview::mockup());
        const Service gmail = narrow.app.snapshot.services[0].service;
        narrow.window->showPlaceholder({ .title = u"Opening Gmail"_s, .body = words::encrypting(gmail.name), .busy = true, .service = gmail });
        save(narrow.window.get(), u"page-encrypting"_s);
        PassphraseBox over(Step::Set, narrow.window.get());
        over.setWindowModality(Qt::WindowModal);
        over.open();
        QTest::qWait(400);
        shootScreen({ narrow.window.get(), &over }, folder + u"/box-over-narrow"_s);
        over.reject();
    }
};

QTEST_MAIN(TestUiPassphrase)
#include "tst_ui_passphrase.moc"
