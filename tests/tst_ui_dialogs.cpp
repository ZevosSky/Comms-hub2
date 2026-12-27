/**
 * @file tst_ui_dialogs.cpp
 * @brief Dialogs, questions, the dock and pop-out windows, driven with the mouse and the keyboard against a fake application.
 */
#include "ui/controls/Text.h"
#include "ui/dialogs/ServiceDialog.h"
#include "ui/window/Messages.h"
#include "ui_driver.h"

#include <QLineEdit>
#include <QMessageBox>
#include <QPixmapCache>
#include <QScreen>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QWindow>

using namespace driver;

class TestUiDialogs : public QObject
{
    Q_OBJECT

private:
    std::unique_ptr<ThemeHost> m_host;

private slots:
    void initTestCase() { m_host = std::make_unique<ThemeHost>([] { return 1.0; }); }
    void cleanup() { expectNoWindows(); }
    void cleanupTestCase() { m_host.reset(); }

    void addDialog()
    {
        Shell shell;
        click(buttonNamed(shell.window.get(), QStringLiteral("Add an app")));
        auto* dialog = shell.window->findChild<ServiceDialog*>();
        QVERIFY(dialog);
        QVERIFY(QTest::qWaitForWindowExposed(dialog));
        const QList<QLineEdit*> fields = dialog->findChildren<QLineEdit*>();
        QCOMPARE(fields.size(), 2);
        QLineEdit* name = fields.at(0);
        QLineEdit* address = fields.at(1);
        auto* save = buttonNamed<QPushButton>(dialog, QStringLiteral("Add app"));
        const auto says = [&](const QString& text)
        {
            return shows<Label>(dialog, text);
        };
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
        address->clear();
        QTest::keyClicks(address, QStringLiteral("nas"));
        QVERIFY(says(QStringLiteral("local network name")));
        address->clear();
        QTest::keyClicks(address, QStringLiteral("javascript:alert(1)"));
        QVERIFY(!save->isEnabled());
        address->clear();
        QTest::keyClicks(address, QStringLiteral("wiki.example.com"));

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
            return shell.window->findChild<QMessageBox*>();
        };
        shell.app.calls.clear();
        QMessageBox* box = ask();
        QVERIFY(box);
        QCOMPARE(box->textFormat(), Qt::PlainText);
        QCOMPARE(box->text(), QStringLiteral("Remove <b>Bank</b>?"));
        QVERIFY(!box->informativeText().contains(QStringLiteral("Bank"))); // that label cannot be made plain
        auto* wipe = buttonNamed(box, QStringLiteral("Also delete its sign-in data and cache"));
        QVERIFY(wipe && !wipe->isChecked());
        shoot(box, QStringLiteral("remove"));
        QTest::keyClick(box, Qt::Key_Return); // the default answer is the harmless one
        settle();
        QCOMPARE(shell.app.calls, QStringList());
        QVERIFY(!shell.window->findChild<QMessageBox*>());

        box = ask();
        click(buttonNamed(box, QStringLiteral("Also delete its sign-in data and cache")));
        click(buttonNamed(box, QStringLiteral("Remove")));
        QCOMPARE(shell.app.calls, QStringList { QStringLiteral("remove app-1 wipe") });
        settle();

        // The window goes while the question is open.
        shell.app.snapshot.activeId = QStringLiteral("app-2");
        shell.app.draw();
        QPointer<QMessageBox> orphan = ask();
        QVERIFY(orphan);
        shell.app.hosts.clear();
        shell.window.reset();
        QVERIFY(!orphan);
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
        QVERIFY(strip->windowFlags().testFlags(Qt::WindowStaysOnTopHint | Qt::FramelessWindowHint));
        const QRect area = QGuiApplication::primaryScreen()->availableGeometry();
        QVERIFY(area.contains(strip->geometry()));
        QVERIFY(area.contains(bubble->geometry()));
        QVERIFY(!strip->geometry().intersects(bubble->geometry()));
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
        QVERIFY(!handle->isVisible());

        // Alt+F4 on any of them does nothing.
        QVERIFY(!strip->close());
        QVERIFY(!bubble->close());
        QTest::keyClick(bubble, Qt::Key_Escape);
        QVERIFY(!dock->isExpanded());
        dock->expand();

        dock->setActive(false);
        QVERIFY(!page.parentWidget()); // at once, so the full window can have it
        settle();
        QCOMPARE(tools(), before);

        // The dock dies while its closed windows still wait to be deleted.
        {
            Application app;
            std::unique_ptr<DockUi> brief(DockUi::create(app, nullptr));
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
        QVERIFY(bubble->geometry().right() < strip->x());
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

        // "Open full window" switches the dock off from inside its own button.
        dialog->close();
        settle();
        shell.app.onCall = [&](const QString& call) { if (call == QLatin1String("full")) { dock->setActive(false); } };
        click(buttonNamed(strip, QStringLiteral("Open full window")));
        settle();
        QVERIFY(!topLevel(Strip) && !topLevel(Bubble));
        dock->setActive(true);
        click(buttonNamed(topLevel(Bubble), QStringLiteral("Open full window")));
        settle();
        QVERIFY(!topLevel(Bubble));
    }

    void bubbleResizesFromItsFreeEdges()
    {
        Dock shell;
        shell.app.snapshot.settings.bubbleSize = QSize(560, 520);
        shell.app.draw();
        DockUi* dock = shell.dock.get();
        dock->setActive(true);
        QWidget* bubble = topLevel(Bubble);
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
        QCOMPARE(resized.first().at(0).toSize(), bubble->size());
        QCOMPARE(bubble->geometry().bottomLeft(), before.bottomLeft());

        const QSize now = bubble->size();
        QTest::mousePress(bubble, Qt::LeftButton, {}, QPoint(0, bubble->height() / 2)); // the anchored side
        QTest::mouseMove(bubble, QPoint(50, bubble->height() / 2));
        QTest::mouseRelease(bubble, Qt::LeftButton, {}, QPoint(50, bubble->height() / 2));
        QCOMPARE(bubble->size(), now);
        QCOMPARE(resized.size(), 1);
    }

    void dockStaysUntilItIsPutAway()
    {
        Dock shell;
        DockUi* dock = shell.dock.get();
        FakePage page;
        dock->showPage(&page);
        dock->setActive(true);
        QWidget* bubble = topLevel(Bubble);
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
