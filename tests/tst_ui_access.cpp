/**
 * @file tst_ui_access.cpp
 * @brief The program for somebody who does not see it, or presses by voice: every control has a name and a kind, says how it
 * stands, and a press that comes by way of a screen reader does what a click does.
 *
 * What the desktops ask of a control is taken from the two bridges of Qt 6.12.1, see `bridge`. No screen reader is needed.
 */
#include "boxes/Box.h"
#include "boxes/SecurityKeyBox.h"
#include "ui/controls/Rows.h"
#include "ui/dialogs/PassphraseBox.h"
#include "ui/dialogs/ServiceDialog.h"
#include "ui_driver.h"

#include <QAbstractItemView>
#include <QAccessible>
#include <QCheckBox>
#include <QFileDialog>
#include <QLineEdit>
#include <QListWidget>
#include <QMap>
#include <QMenu>
#include <QPushButton>
#include <QRadioButton>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QStandardPaths>

using namespace driver;
using namespace Qt::StringLiterals;

namespace
{

/** What UI Automation on Windows and AT-SPI on Linux offer for an interface, and what they then ask of it. */
namespace bridge
{

void act(QAccessibleInterface& face, const QString& action)
{
    if (QAccessibleActionInterface* const actions = face.actionInterface()) { actions->doAction(action); }
}

/** Every action that may come, with the names of the ways that lead to it. */
QMap<QString, QStringList> waysOf(QAccessibleInterface& face)
{
    QMap<QString, QStringList> ways;
    const QAccessible::State state = face.state();
    if (state.checkable) { ways[QAccessibleActionInterface::toggleAction()].append(u"Toggle"_s); }
    ways[QAccessibleActionInterface::pressAction()].append(u"Invoke"_s);
    if (face.role() == QAccessible::RadioButton) { ways[QAccessibleActionInterface::pressAction()].append(u"SelectionItem.Select"_s); }
    if (state.expandable) { ways[QAccessibleActionInterface::showMenuAction()].append(u"ExpandCollapse"_s); }
    QStringList named = face.actionInterface()->actionNames();
    named.removeAll(QAccessibleActionInterface::setFocusAction());
    for (const QString& action : std::as_const(named)) { ways[action].append(u"DoAction"_s); }
    return ways;
}

/** Value.SetValue: how a word that is spoken gets into a field. */
void setValue(QAccessibleInterface& face, const QString& text) { face.setText(QAccessible::Value, text); }

/** SelectionItem.Select for an entry of a list. */
void select(QAccessibleInterface& entry)
{
    QAccessibleSelectionInterface* const list = entry.parent()->selectionInterface();
    QVERIFY(list);
    list->clear();
    QVERIFY(list->select(&entry));
}

} // namespace bridge

QAccessibleInterface& faceOf(QObject* object)
{
    QAccessibleInterface* const face = QAccessible::queryAccessibleInterface(object);
    Q_ASSERT(face);
    return *face;
}

QString nameOf(const QAccessibleInterface& face) { return face.text(QAccessible::Name); }

/** Goes through all that is to be seen, as they do. */
void walk(QAccessibleInterface& face, const std::function<void(QAccessibleInterface&)>& visit)
{
    if (face.state().invisible) { return; }
    visit(face);
    for (int i = 0; i < face.childCount(); ++i) { if (QAccessibleInterface* const child = face.child(i)) { walk(*child, visit); } }
}

QList<QAccessibleInterface*> buttonsIn(const QWidgetList& windows)
{
    QList<QAccessibleInterface*> found;
    for (QWidget* window : windows)
    {
        walk(faceOf(window), [&](QAccessibleInterface& face)
        {
            const auto* const button = qobject_cast<QAbstractButton*>(face.object());
            if (button && !button->size().isEmpty()) { found.append(&face); }
        });
    }
    return found;
}

/** How it says that it stands. */
QString looksOf(const QAccessibleInterface& face)
{
    const QAccessible::State state = face.state();
    QStringList parts { nameOf(face), QString::number(face.role()), face.text(QAccessible::Description), face.text(QAccessible::Value) };
    if (state.checkable) { parts.append(state.checked ? u"on"_s : u"off"_s); }
    if (state.expandable) { parts.append(state.expanded ? u"open"_s : u"closed"_s); }
    if (state.disabled) { parts.append(u"disabled"_s); }
    if (state.pressed) { parts.append(u"held"_s); }
    return parts.join(u'|');
}

/** Something to press at. Made anew for each press. */
class Scene
{
public:
    virtual ~Scene() = default;
    virtual QWidgetList windows() const = 0;
    virtual QStringList calls() const = 0;                  ///< What the program was asked to do.

    /** That, and everything that is on the screen. */
    QStringList stand() const
    {
        QStringList all;
        for (QWidget* window : QApplication::topLevelWidgets())
        {
            if (!window->isVisible()) { continue; }
            QStringList looks;
            walk(faceOf(window), [&](QAccessibleInterface& face)
            {
                // A scroll bar comes with the mouse, and what has neither a kind nor a name is only painted, such as a shade at an edge.
                const bool isMute = face.role() == QAccessible::ScrollBar || (face.role() == QAccessible::Client && nameOf(face).isEmpty());
                if (!isMute) { looks.append(looksOf(face)); }
            });
            looks.sort();                                   // A mouse lifts what it may be about to drag above its neighbours.
            all.append(u"Window "_s + window->windowTitle() + u'\n' + looks.join(u'\n'));
        }
        all.sort();
        return calls() + all;
    }
};

class FullScene : public Scene
{
public:
    explicit FullScene(const HubSnapshot& snapshot = preview::sample()) : shell(true, { 1280, 820 }, snapshot)
    {
        QObject::connect(shell.window.get(), &MainWindow::closeRequested, shell.window.get(), [this] { shell.app.calls.append(u"close"_s); });
    }
    QWidgetList windows() const override { return { shell.window.get() }; }
    QStringList calls() const override { return shell.app.calls; }

    Shell shell;
};

/** With the bar above the page, a message that offers something, and a list that is open where the theme has lists. */
class BusyScene : public FullScene
{
public:
    BusyScene()
    {
        shell.window->openFind();
        shell.window->showStatus(u"Slack has gone to sleep."_s, Tone::Info, { u"Undo"_s, [this] { shell.app.calls.append(u"undo"_s); } });
        for (QAccessibleInterface* face : buttonsIn(windows()))
        {
            if (face->state().expandable || nameOf(*face) == u"Sleep after"_s) { static_cast<QAbstractButton*>(face->object())->click(); break; }
        }
        atRest(shell.window.get());
    }
};

/** No page: a sentence and what helps. */
class TroubleScene : public FullScene
{
public:
    TroubleScene()
    {
        shell.window->showPlaceholder({ .title = u"Team wiki didn't load"_s, .body = u"The network connection was lost."_s,
                                        .offer = PagePlaceholder::Offer::Retry, .error = u"ERR_CONNECTION_RESET"_s,
                                        .address = u"wiki.example.com"_s, .service = shell.app.snapshot.services.at(5).service });
        atRest(shell.window.get());
    }
};

class DialogScene : public FullScene
{
public:
    /** An empty id: a new app. */
    explicit DialogScene(const QString& id)
    {
        shell.window->editService(id);
        settle();
        m_dialog = shell.window->findChild<ServiceDialog*>();
    }
    QWidgetList windows() const override { return { m_dialog }; }

private:
    QPointer<QWidget> m_dialog;
};

class DockScene : public Scene
{
public:
    explicit DockScene(bool open)
    {
        m_dock.dock->setActive(true, open);
        settle();
        for (QWidget* window : { topLevel(Handle), topLevel(Strip), topLevel(Bubble) }) { if (window && window->isVisible()) { m_windows.append(window); } }
        for (QWidget* window : std::as_const(m_windows)) { atRest(window); }
    }
    QWidgetList windows() const override { return m_windows; }
    QStringList calls() const override { return m_dock.app.calls; }

private:
    Dock m_dock;
    QWidgetList m_windows;
};

class BoxScene : public Scene
{
public:
    explicit BoxScene(std::unique_ptr<Box> box) : m_box(std::move(box))
    {
        QObject::connect(m_box.get(), &Box::finished, m_box.get(), [this](int answer) { m_calls.append(u"answer %1"_s.arg(answer)); });
        m_box->show();
        settle();
    }
    QWidgetList windows() const override { return { m_box.get() }; }
    QStringList calls() const override { return m_calls; }

private:
    QStringList m_calls;
    std::unique_ptr<Box> m_box;
};

struct Place
{
    const char* name;
    std::function<std::unique_ptr<Scene>()> make;
};

template <typename Kind, typename... Values> Place sceneOf(const char* name, Values... values)
{
    return { name, [=] { return std::unique_ptr<Scene>(std::make_unique<Kind>(values...)); } };
}

template <typename Make> Place boxScene(const char* name, Make make)
{
    return { name, [=] { return std::unique_ptr<Scene>(std::make_unique<BoxScene>(make())); } };
}

std::unique_ptr<Box> keyBox(const SecurityKeyBox::State& state)
{
    auto box = std::make_unique<SecurityKeyBox>(u"Bank"_s, u"bank.example"_s, nullptr);
    box->setState(state);
    return box;
}

/** An app that is loading, one that failed, one asleep, one hidden: every kind of row is in the first. */
QList<Place> everyPlace()
{
    HubSnapshot late = preview::sample();                   // Another half of the commands.
    late.update.status = UpdateInfo::Status::Available;
    late.update.latestVersion = u"2.1.0"_s;
    late.update.canInstall = true;
    late.protection = {};
    late.protection.state = DiskProtection::State::Encrypted;
    late.protection.key = DiskProtection::Key::Passphrase;
    late.activeId = u"app-1"_s;
    late.services[0].hasRememberedPermissions = true;
    late.settings.memorySaver = false;                      // "Sleep after" is off then.
    return {
        sceneOf<FullScene>("window"), sceneOf<FullScene>("window, other settings", late),
        sceneOf<BusyScene>("window with a find bar, a message and an open list"),
        sceneOf<TroubleScene>("window without a page"),
        sceneOf<DialogScene>("a new app", QString()),
        sceneOf<DialogScene>("an app of the user's own", u"app-1"_s), sceneOf<DialogScene>("a built-in app", u"gmail"_s),
        sceneOf<DockScene>("dock", true), sceneOf<DockScene>("folded dock", false),
        boxScene("question", []
        {
            auto box = std::make_unique<Box>(u"Comms Hub"_s, u"Remove Team wiki?"_s, u"You can add it again."_s, QStringList { u"Cancel"_s, u"Remove"_s }, nullptr);
            box->setWarning();
            box->setCheckBox(new SwitchRow(u"Delete its data as well"_s, false, nullptr));
            return box;
        }),
        boxScene("a line to type", [] { return std::unique_ptr<Box>(new TextBox(u"Page"_s, u"A page asks"_s, u"Your name?"_s, {}, { u"Cancel"_s, u"OK"_s }, nullptr)); }),
        boxScene("passphrase", [] { return std::unique_ptr<Box>(new PassphraseBox(PassphraseStep::Change, nullptr)); }),
        boxScene("key: PIN", [] { return keyBox({ .step = SecurityKeyBox::Step::NewPin, .minimumLength = 4 }); }),
        boxScene("key: accounts", [] { return keyBox({ .step = SecurityKeyBox::Step::Account, .accounts = { u"ann@bank.example"_s, u"bob@bank.example"_s } }); }),
    };
}

/** What a screen reader is told while it lives. */
class Ear
{
public:
    Ear()
    {
        s_heard.clear();
        QAccessible::setActive(true);
        QAccessible::installUpdateHandler([](QAccessibleEvent* event)
        {
            const QAccessibleInterface* const face = event->accessibleInterface();
            if (!face) { return; }
            QString what;
            if (event->type() == QAccessible::Announcement) { what = u"says "_s + static_cast<QAccessibleAnnouncementEvent*>(event)->message(); }
            else if (event->type() == QAccessible::SelectionAdd) { what = u"chosen"_s; } // The only one of its kind that Qt's bridge on Windows passes on.
            else if (event->type() == QAccessible::StateChanged)
            {
                const QAccessible::State changed = static_cast<QAccessibleStateChangeEvent*>(event)->changedStates();
                const QAccessible::State now = face->state();
                if (changed.checked) { what = now.checked ? u"on"_s : u"off"_s; }
                if (changed.expanded) { what = now.expanded ? u"open"_s : u"closed"_s; }
                if (changed.disabled) { what = now.disabled ? u"disabled"_s : u"enabled"_s; }
            }
            if (!what.isEmpty()) { s_heard.append(nameOf(*face) + u": "_s + what); }
        });
    }
    ~Ear()
    {
        QAccessible::installUpdateHandler(nullptr);
        QAccessible::setActive(false);
    }
    static QStringList heard() { return std::exchange(s_heard, {}); }

private:
    static inline QStringList s_heard;
};

} // namespace

class TestUiAccess : public QObject
{
    Q_OBJECT

private:
    std::unique_ptr<ThemeHost> m_host;
    QHash<QString, bool> m_pressed;

    static QAccessibleInterface* named(QWidget* window, const QString& name)
    {
        const QList<QAccessibleInterface*> all = buttonsIn({ window });
        const auto found = std::ranges::find_if(all, [&](const QAccessibleInterface* face) { return nameOf(*face) == name; });
        return found == all.end() ? nullptr : *found;
    }

private slots:
    void initTestCase_data() { eachTheme(); }
    void initTestCase()
    {
        m_host = std::make_unique<ThemeHost>([] { return 1.0; });
        // Qt's own window for files begins where the last one was, also that of another program. Only the first one can then go back from our folder.
        const QFileDialog first(nullptr, {}, QStandardPaths::writableLocation(QStandardPaths::PicturesLocation));
    }
    void init()
    {
        QFETCH_GLOBAL(QString, theme);
        wear(theme);
    }
    void cleanup() { expectNoWindows(); }
    void cleanupTestCase() { m_host.reset(); }

    void everyControlSaysWhatItIs()
    {
        for (const Place& place : everyPlace())
        {
            const std::unique_ptr<Scene> scene = place.make();
            int controls = 0;
            for (QWidget* window : scene->windows())
            {
                walk(faceOf(window), [&](QAccessibleInterface& face)
                {
                    auto* const widget = qobject_cast<QWidget*>(face.object());
                    const bool isControl = widget && !widget->size().isEmpty()
                        && (qobject_cast<QAbstractButton*>(widget) || qobject_cast<QLineEdit*>(widget) || qobject_cast<QAbstractItemView*>(widget));
                    if (!isControl) { return; }
                    ++controls;
                    const QString where = u"%1: \"%2\", %3"_s.arg(QLatin1StringView(place.name), nameOf(face), QLatin1StringView(widget->metaObject()->className()));
                    QVERIFY2(!nameOf(face).trimmed().isEmpty(), qPrintable(where));
                    const bool isTwice = face.role() != QAccessible::EditableText && face.text(QAccessible::Description) == nameOf(face);
                    QVERIFY2(!isTwice, qPrintable(where + u" says it twice"_s));
                    const QAccessible::Role role = face.role();
                    const bool isKnown = qobject_cast<QLineEdit*>(widget) ? role == QAccessible::EditableText
                        : qobject_cast<QAbstractItemView*>(widget) ? role == QAccessible::List
                        : qobject_cast<QRadioButton*>(widget) ? role == QAccessible::RadioButton
                        : qobject_cast<QCheckBox*>(widget) ? role == QAccessible::CheckBox
                        : role == QAccessible::Button || (role == QAccessible::StaticText && !widget->isEnabled());
                    QVERIFY2(isKnown, qPrintable(where + u" has the role "_s + QString::number(role)));
                    // All of it answers to a finger or a pointer, not only a mark in it.
                    if (qobject_cast<QAbstractButton*>(widget)) { QCOMPARE(face.rect(), QRect(widget->mapToGlobal(QPoint(0, 0)), widget->size())); }
                });
                if (QTest::currentTestFailed()) { return; }
            }
            QVERIFY2(controls > 0, place.name);
        }
    }

    /** Each control of each scene, by each action that may be asked of it, against the mouse. What was there before is not done again. */
    void aPressIsAClick_data()
    {
        QTest::addColumn<int>("place");
        const QList<Place> places = everyPlace();
        for (int i = 0; i < places.size(); ++i) { QTest::newRow(places.at(i).name) << i; }
    }
    void aPressIsAClick()
    {
        QFETCH_GLOBAL(QString, theme);
        QFETCH(int, place);
        // What moves would only make it longer.
        motion::setReduced(true);
        const auto again = qScopeGuard([] { motion::setReduced(false); });
        const auto make = everyPlace().at(place).make;
        const auto pressable = [](const Scene& scene, qsizetype index)
        {
            QAccessibleInterface* const face = buttonsIn(scene.windows()).at(index);
            hitAt(static_cast<QWidget*>(face->object()));   // Scrolls there. The title bar says what has gone from the panel.
            return face;
        };
        QList<qsizetype> news;
        {
            const std::unique_ptr<Scene> scene = make();
            const QList<QAccessibleInterface*> all = buttonsIn(scene->windows());
            QVERIFY(!all.isEmpty());
            for (qsizetype i = 0; i < all.size(); ++i)
            {
                const QString window = QLatin1StringView(static_cast<QWidget*>(all.at(i)->object())->window()->metaObject()->className());
                if (!std::exchange(m_pressed[u"%1 %2 %3"_s.arg(theme, window, looksOf(*all.at(i)))], true)) { news.append(i); }
            }
        }
        settle();
        for (const qsizetype index : std::as_const(news))
        {
            QStringList expected;
            QString what;
            QMap<QString, QStringList> ways;
            {
                const std::unique_ptr<Scene> scene = make();
                QAccessibleInterface* const face = pressable(*scene, index);
                auto* const button = static_cast<QWidget*>(face->object());
                what = looksOf(*face);
                ways = bridge::waysOf(*face);
                QWidget* const hit = hitAt(button);
                QVERIFY2(hit == button || button->isAncestorOf(hit), qPrintable(what));
                const bool isOn = !face->state().disabled && face->role() != QAccessible::StaticText;
                if (isOn) { QTest::mouseClick(hit, Qt::LeftButton, {}, hit->mapFromGlobal(face->rect().center())); } // Where it says it is.
                settle();
                for (QWidget* window : QApplication::topLevelWidgets()) { QVERIFY(atRest(window)); }
                expected = scene->stand();
            }
            settle();
            for (const auto& [action, names] : ways.asKeyValueRange())
            {
                const std::unique_ptr<Scene> scene = make();
                bridge::act(*pressable(*scene, index), action);
                settle();
                // Qt's own way of pressing takes 100 ms, and something may still move.
                if (QTest::qWaitFor([&] { return scene->stand() == expected; }, 400)) { continue; }
                QStringList differs { what + u", by "_s + names.join(u" or "_s) };
                QStringList clicked = expected.join(u'\n').split(u'\n');
                for (const QString& line : scene->stand().join(u'\n').split(u'\n'))
                {
                    if (!clicked.removeOne(line)) { differs.append(u"  only this way: "_s + line); }
                }
                for (const QString& line : std::as_const(clicked)) { differs.append(u"  only a click:  "_s + line); }
                QFAIL(qPrintable(differs.join(u'\n')));
            }
            settle();
        }
    }

    /** The switch waits for the answer. Until then, and after a "no", it says how things are. */
    void aSwitchTurnsOnlyWhenItIsSo()
    {
        Shell shell;
        const Ear ear;
        QAccessibleInterface* const encrypt = named(shell.window.get(), u"Encrypt sign-ins (trial)"_s);
        QVERIFY(encrypt && encrypt->state().checked);
        shell.app.calls.clear();
        ear.heard();
        bridge::act(*encrypt, QAccessibleActionInterface::toggleAction());
        QVERIFY(shell.app.calls.isEmpty());                 // Nobody waits here until a question has been answered.
        settle();
        QCOMPARE(shell.app.calls, QStringList { u"decrypt"_s });
        QVERIFY(encrypt->state().checked);
        QCOMPARE(ear.heard(), QStringList());
        shell.app.snapshot.protection.state = DiskProtection::State::Off;
        shell.app.draw();
        QVERIFY(!encrypt->state().checked);
        QVERIFY(ear.heard().contains(u"Encrypt sign-ins (trial): off"_s));

        // One that nobody is asked about, and that is what it was asked to be at once.
        QAccessibleInterface* const sleep = named(shell.window.get(), u"Put idle apps to sleep"_s);
        QVERIFY(sleep && sleep->state().checked);
        bridge::act(*sleep, QAccessibleActionInterface::toggleAction());
        settle();
        QVERIFY(!shell.app.snapshot.settings.memorySaver && !sleep->state().checked);
        QVERIFY(ear.heard().contains(u"Put idle apps to sleep: off"_s));
    }

    void ofSeveralOneIsChosen()
    {
        Shell shell;
        const Ear ear;
        MainWindow* const window = shell.window.get();
        if (QAccessibleInterface* const closed = named(window, u"Light or dark"_s); closed)
        {
            // This theme shows the values only in a list that opens.
            QVERIFY(closed->state().expandable && closed->state().collapsed && !closed->state().expanded);
            QCOMPARE(closed->text(QAccessible::Description), u"Dark"_s);
            bridge::act(*closed, QAccessibleActionInterface::showMenuAction());
            settle();
            QVERIFY(closed->state().expanded && !closed->state().collapsed);
            QVERIFY(ear.heard().contains(u"Light or dark: open"_s));
            bridge::act(*closed, QAccessibleActionInterface::showMenuAction());
            settle();
            QVERIFY(closed->state().collapsed);
            QVERIFY(ear.heard().contains(u"Light or dark: closed"_s));
            QVERIFY(atRest(window));
            bridge::act(*closed, QAccessibleActionInterface::showMenuAction());
            settle();
        }
        QCOMPARE(int(shell.app.snapshot.settings.appearance), int(Appearance::Dark));
        for (const auto& [name, appearance] : { std::pair(u"Light"_s, Appearance::Light), std::pair(u"System"_s, Appearance::System) })
        {
            if (!named(window, name)) { bridge::act(*named(window, u"Light or dark"_s), QAccessibleActionInterface::showMenuAction()); settle(); }
            QAccessibleInterface* const one = named(window, name);
            QVERIFY(one);
            ear.heard();
            bridge::act(*one, QAccessibleActionInterface::toggleAction());
            settle();
            QCOMPARE(int(shell.app.snapshot.settings.appearance), int(appearance));
            const QStringList heard = ear.heard();
            QVERIFY(heard.contains(name + u": on"_s));
#ifdef Q_OS_WIN
            QVERIFY(heard.contains(name + u": chosen"_s));  // Its mark alone Qt does not pass on there.
#endif
            int chosen = 0;
            const auto* const group = static_cast<QWidget*>(one->object())->parentWidget();
            QCOMPARE(group->accessibleName(), u"Light or dark"_s); // Else "Light" would come from nowhere.
            for (const QRadioButton* each : group->findChildren<QRadioButton*>()) { chosen += each->isChecked(); }
            QCOMPARE(chosen, 1);
        }
    }

    /** "Lower" alone could be anything, and whoever presses it stays on it: what it has come to has to be said. */
    void aStepperSaysWhatItSetsAndWhereItIs()
    {
        Shell shell;
        const Ear ear;
        QAccessibleInterface* const higher = named(shell.window.get(), u"Higher"_s);
        QVERIFY(higher);
        QCOMPARE(higher->text(QAccessible::Description), u"Dock height"_s);
        QCOMPARE(nameOf(*higher->parent()), u"Dock height"_s);
        const auto height = [&] { return u"%1 px"_s.arg(shell.app.snapshot.settings.dockHeight); };
        const QString before = height();
        // What nobody can ever press is no button.
        QCOMPARE(int(named(shell.window.get(), before)->role()), int(QAccessible::StaticText));
        ear.heard();
        bridge::act(*higher, QAccessibleActionInterface::pressAction());
        settle();
        QVERIFY(height() != before);
        QVERIFY(ear.heard().contains(u"Dock height: says "_s + height()));
        shell.app.snapshot.settings.dockHeight -= 100;      // Somebody else, for example a mouse at the edge of the dock.
        shell.app.draw();
        QVERIFY(!ear.heard().join(u'\n').contains(u": says "_s));
        QCOMPARE(named(shell.window.get(), u"Move up"_s)->text(QAccessible::Description), u"Move up (Alt+Up)"_s);
    }

    /** With the keyboard on it a sign that has nothing left to do stays, but it does and says as if it were off. */
    void whatHasNothingToDoSaysSo()
    {
        Shell shell;
        const Ear ear;
        QAccessibleInterface* const back = named(shell.window.get(), u"Back"_s);
        auto* const button = static_cast<QAbstractButton*>(back->object());
        shell.window->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(shell.window.get()));
        button->setFocus(Qt::TabFocusReason);
        QVERIFY(button->hasFocus() && !back->state().disabled);
        ear.heard();
        shell.app.snapshot.services[0].state.canGoBack = false;
        shell.app.draw();
        QVERIFY(button->isEnabled() && back->state().disabled);
        QVERIFY(ear.heard().contains(u"Back: disabled"_s));
        shell.app.calls.clear();
        for (const QString& action : bridge::waysOf(*back).keys()) { bridge::act(*back, action); }
        QTest::qWait(150);                                  // Qt's own way of pressing takes 100 ms.
        QCOMPARE(shell.app.calls, QStringList());

        // Without the keyboard on it Qt says so, and nothing may have said the opposite before.
        button->clearFocus();
        shell.app.snapshot.services[0].state.canGoBack = true;
        shell.app.draw();
        ear.heard();
        shell.app.snapshot.services[0].state.canGoBack = false;
        shell.app.draw();
        QVERIFY(!button->isEnabled());
        const QStringList heard = ear.heard();
        QVERIFY2(heard.contains(u"Back: disabled"_s) && !heard.contains(u"Back: enabled"_s), qPrintable(heard.join(u'\n')));

        // The same for a word in a row of the settings.
        QAccessibleInterface* const check = named(shell.window.get(), u"Check now"_s);
        static_cast<QWidget*>(check->object())->setFocus(Qt::TabFocusReason);
        QVERIFY(!check->state().disabled);
        shell.app.snapshot.update.status = UpdateInfo::Status::Checking;
        shell.app.draw();
        QCOMPARE(shell.window->focusWidget(), check->object());
        QVERIFY(check->state().disabled);
        QVERIFY(ear.heard().contains(u"Check now: disabled"_s));
    }

    void onlyTheOpenAppIsOpen()
    {
        Shell shell;
        const Ear ear;
        const auto saysOpen = [&](const char* id) { return faceOf(tile(shell.window.get(), QString::fromLatin1(id))).text(QAccessible::Description) == u"open"_s; };
        QVERIFY(saysOpen("gmail") && !saysOpen("slack"));
        shell.app.selectService(u"slack"_s);
        QVERIFY(!saysOpen("gmail") && saysOpen("slack"));
        QAccessibleInterface* const find = named(shell.window.get(), u"Find in page"_s);
        QVERIFY(find->state().checkable && !find->state().checked);
        shell.window->openFind();
        QVERIFY(find->state().checked);
        QVERIFY(ear.heard().contains(u"Find in page: on"_s));
        QVERIFY(!named(shell.window.get(), u"Reload"_s)->state().checkable);
        QVERIFY(!named(shell.window.get(), u"Close the settings"_s)->state().checkable); // It is called "Settings" when they are closed.
    }

    /** The mouse can't click there either. */
    void aQuestionComesFirst()
    {
        Shell shell;
        QAccessibleInterface* const sleep = named(shell.window.get(), u"Put idle apps to sleep"_s);
        shell.app.calls.clear();
        for (const Qt::WindowModality modality : { Qt::WindowModal, Qt::ApplicationModal })
        {
            for (QWidget* parent : { static_cast<QWidget*>(shell.window.get()), static_cast<QWidget*>(nullptr) })
            {
                if (!parent && modality == Qt::WindowModal) { continue; } // It holds nothing.
                Box question(u"Comms Hub"_s, u"Really?"_s, {}, { u"No"_s, u"Yes"_s }, parent);
                question.setWindowModality(modality);
                question.show();
                settle();
                bridge::act(*sleep, QAccessibleActionInterface::toggleAction());
                QTest::qWait(150);
                QCOMPARE(shell.app.calls, QStringList());
                bridge::act(faceOf(question.buttons().at(1)), QAccessibleActionInterface::pressAction());
                QTRY_COMPARE(question.result(), 1);
                QVERIFY(!question.isVisible());
            }
        }
        // One that nobody has to answer holds nobody.
        Box beside(u"Comms Hub"_s, u"By the way"_s, {}, { u"Close"_s }, nullptr);
        beside.setWindowModality(Qt::NonModal);
        beside.show();
        bridge::act(*sleep, QAccessibleActionInterface::toggleAction());
        settle();
        QCOMPARE(shell.app.calls, QStringList { u"settings"_s });
    }

    /** Pages ask when they like, so several can be open above one window. The latest lies on top, and is the one that the mouse can answer. */
    void ofSeveralQuestionsTheLatestIsAnswered()
    {
        Shell shell;
        shell.window->editService(QString());
        settle();
        const QPointer<ServiceDialog> form = shell.window->findChild<ServiceDialog*>();
        QVERIFY(form && form->isVisible());
        Box first(u"Comms Hub"_s, u"Allow the microphone?"_s, {}, { u"No"_s, u"Yes"_s }, shell.window.get());
        Box second(u"Comms Hub"_s, u"Leave this page?"_s, {}, { u"Stay"_s, u"Leave"_s }, shell.window.get());
        for (Box* question : { &first, &second })
        {
            question->setWindowModality(Qt::WindowModal);
            question->show();
            settle();
        }
        const auto press = [](QAbstractButton* button)
        {
            bridge::act(faceOf(button), QAccessibleActionInterface::pressAction());
            QTest::qWait(150);
        };
        QAbstractButton* const cancel = buttonNamed(form, u"Cancel"_s) ? buttonNamed(form, u"Cancel"_s) : buttonNamed(form, u"Close"_s);
        QVERIFY(cancel);
        press(cancel);
        press(first.buttons().at(1));
        QVERIFY(form && form->isVisible() && first.isVisible() && second.isVisible());
        press(second.buttons().at(1));
        QCOMPARE(second.result(), 1);
        QVERIFY(!second.isVisible() && first.isVisible());
        press(cancel);
        QVERIFY(form && form->isVisible());
        press(first.buttons().at(1));
        QCOMPARE(first.result(), 1);
        QVERIFY(!first.isVisible());
        press(cancel);
        QVERIFY(!form || !form->isVisible());
    }

    void aSpokenWordIsLookedFor()
    {
        Shell shell;
        shell.window->openFind();
        auto* const field = shell.window->findChild<FindBarView*>()->findChild<QLineEdit*>();
        shell.app.calls.clear();
        bridge::setValue(faceOf(field), u"invoice"_s);
        QTRY_COMPARE(shell.app.calls, QStringList { u"find 'invoice' 1"_s });
        // The bar is made anew with another theme, and nobody has asked for anything.
        shell.app.calls.clear();
        wear(ThemeHost::instance().themeId() == u"type"_s ? u"soft"_s : u"type"_s);
        QTest::qWait(300);
        QCOMPARE(shell.window->findChild<FindBarView*>()->text(), u"invoice"_s);
        QCOMPARE(shell.app.calls, QStringList());
    }

    /** A screen reader marks an entry of a list without going there. The box signed in with the one where the keyboard was. */
    void theAccountWithTheMarkIsTheOneThatSignsIn()
    {
        SecurityKeyBox box(u"Bank"_s, u"bank.example"_s, nullptr);
        QSignalSpy chosen(&box, &SecurityKeyBox::accountChosen);
        box.show();
        box.setState({ .step = SecurityKeyBox::Step::Account, .accounts = { u"ann@bank.example"_s, u"bob@bank.example"_s, u"eve@bank.example"_s } });
        auto* const list = box.findChild<QListWidget*>();
        list->setCurrentRow(0);
        QAccessibleInterface& face = faceOf(list);
        QCOMPARE(face.childCount(), 3);
        bridge::select(*face.child(2));
        QCOMPARE(list->selectedItems().size(), 1);
        QCOMPARE(list->selectedItems().constFirst()->text(), u"eve@bank.example"_s);
        QVERIFY(box.buttons().at(1)->isEnabled());
        bridge::act(faceOf(box.buttons().at(1)), QAccessibleActionInterface::pressAction());
        QTRY_COMPARE(chosen.size(), 1);
        QCOMPARE(chosen.at(0).at(0).toInt(), 2);
        box.reject();
    }

    void theMenuOfAnAppComesAndGoes()
    {
        Shell shell;
        shell.app.calls.clear();
        // What the desktops call "show menu" is the menu, and not the app.
        bridge::act(faceOf(tile(shell.window.get(), u"slack"_s)), QAccessibleActionInterface::showMenuAction());
        QTest::qWait(150);
        const QPointer<QMenu> menu = shell.window->findChild<QMenu*>();
        QCOMPARE(shell.app.calls, QStringList());
        QVERIFY(menu && menu->isVisible());
        QAccessibleInterface& face = faceOf(menu);
        QCOMPARE(nameOf(face), u"Slack"_s);
        QAccessibleInterface* sleep = nullptr;
        for (int i = 0; i < face.childCount(); ++i) { if (nameOf(*face.child(i)) == u"Sleep"_s) { sleep = face.child(i); } }
        QVERIFY(sleep);
        bridge::act(*sleep, QAccessibleActionInterface::pressAction());
        settle();
        QCOMPARE(shell.app.calls, QStringList { u"sleep slack"_s });
        QVERIFY(!menu || !menu->isVisible());
    }

    /** Windows offers Toggle for an entry with a mark, and Qt's own answers only to a press. */
    void anEntryWithAMarkTurns()
    {
        Shell shell;
        const auto open = [&]
        {
            shell.app.calls.clear();
            bridge::act(faceOf(tile(shell.window.get(), u"slack"_s)), QAccessibleActionInterface::showMenuAction());
            settle();
            const QList<QMenu*> menus = shell.window->findChildren<QMenu*>();
            const auto found = std::ranges::find_if(menus, &QMenu::isVisible);
            return found == menus.end() ? nullptr : *found;
        };
        int marked = 0;
        QMenu* menu = open();
        QVERIFY(menu);
        const int entries = int(menu->actions().size());
        for (int i = 0; i < entries; ++i)
        {
            QAction* const action = menu->actions().at(i);
            if (!action->isCheckable()) { continue; }
            ++marked;
            QAccessibleInterface& face = *faceOf(menu).child(i);
            const QString what = nameOf(face);
            QCOMPARE(what, action->text());
            QCOMPARE(int(face.role()), int(QAccessible::MenuItem));
            QCOMPARE(face.parent(), &faceOf(menu));
            QCOMPARE(faceOf(menu).indexOfChild(&face), i);
            QCOMPARE(face.rect(), menu->actionGeometry(action).translated(menu->mapToGlobal(QPoint(0, 0))));
            QVERIFY(face.state().checkable && !face.state().disabled && !face.state().invisible);
            QCOMPARE(bool(face.state().checked), action->isChecked());
            const QMap<QString, QStringList> ways = bridge::waysOf(face);
            QVERIFY(ways.contains(QAccessibleActionInterface::toggleAction()));

            const HubSnapshot before = shell.app.snapshot;
            QTest::mouseClick(menu, Qt::LeftButton, {}, menu->actionGeometry(action).center());
            settle();
            const QStringList clicked = shell.app.calls;
            QVERIFY(!clicked.isEmpty());
            for (const QString& way : ways.keys())
            {
                shell.app.snapshot = before;
                shell.app.draw();
                menu = open();
                QVERIFY(menu);
                bridge::act(*faceOf(menu).child(i), way);
                settle();
                QVERIFY2(shell.app.calls == clicked, qPrintable(what + u", by "_s + ways.value(way).join(u" or "_s) + u": "_s + shell.app.calls.join(u' ')));
                QVERIFY(std::ranges::none_of(shell.window->findChildren<QMenu*>(), &QMenu::isVisible));
            }
            shell.app.snapshot = before;
            shell.app.draw();
            menu = open();
            QVERIFY(menu);
        }
        QVERIFY(marked > 0);
        menu->close();
    }
};

QTEST_MAIN(TestUiAccess)
#include "tst_ui_access.moc"
