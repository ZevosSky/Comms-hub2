/**
 * @file Presses.cpp
 * @brief See Presses.h.
 *
 * Complaints: "press-ignored" (a button that did not go down), "clicked-twice", "press-lost" (a click without its effect),
 * "press-wrong" (a click with another effect, or with its own twice), "focus-jumped" (away from a field while somebody types).
 */
#include "Presses.h"

#include "ConfigDiff.h"
#include "Controls.h"
#include "State.h"
#include "pages/Pages.h"

#include "app/HubApp.h"
#include "boxes/InputHold.h"
#include "boxes/InputTime.h"
#include "boxes/Sheet.h"
#include "core/ConfigStore.h"
#include "core/ServiceManager.h"
#include "ui/PanelModel.h"
#include "ui/ThemeHost.h"
#include "ui/Views.h"
#include "ui/Windows.h"
#include "ui/controls/Rows.h"
#include "ui/panel/PanelRows.h"
#include "ui/window/MessageStrip.h"
#include "ui/window/Messages.h"
#include "ui/window/PageFrame.h"
#include "ui/window/ServiceList.h"

#include <QAbstractAnimation>
#include <QApplication>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPointer>
#include <QStyleHints>
#include <QTimer>
#include <QWindow>

#include <algorithm>
#include <cstdlib>

using namespace Qt::StringLiterals;
using namespace hub;

namespace stress
{

namespace
{

// The program's own times, from RowPanel.cpp and MainWindow.cpp, with a little more for the way there.
constexpr int ClocksDifferMs = 30;
constexpr int QuestionRestMs = 680 + ClocksDifferMs;        ///< InputHold::HoldMs, and what two clocks may differ.
constexpr int MostLinks = 10;                               ///< app/LinkOpener.h.
constexpr int LinksWithinMs = 5000;
constexpr int RowRestMs = 500 + 80;
constexpr int NarrowWidth = 1000;

const PanelRow* rowAround(const QWidget& widget)
{
    for (const QWidget* one = &widget; one && !one->isWindow(); one = one->parentWidget()) { if (const auto* row = qobject_cast<const PanelRow*>(one)) { return row; } }
    return nullptr;
}

template <typename Part> const Part* partAround(const QWidget& widget)
{
    for (const QWidget* one = &widget; one && !one->isWindow(); one = one->parentWidget()) { if (const auto* part = qobject_cast<const Part*>(one)) { return part; } }
    return nullptr;
}

QString labelOf(const QAbstractButton& button) { return button.accessibleName().isEmpty() ? button.text() : button.accessibleName(); }

/** What a button in a row of the panel is for. */
panel::Action actionOf(const PanelRow& row, const QAbstractButton& button)
{
    const panel::Item& item = row.item();
    const QString label = labelOf(button);
    switch (item.kind)
    {
    case panel::Kind::Switch: return item.action;
    case panel::Kind::Choice:
        for (int i = 0; i < item.options.size(); ++i) { if (label == item.options.at(i).text) { return item.choose(i); } }
        return {};
    case panel::Kind::Stepper:
        if (label == item.less.text) { return item.less.action; }
        if (label == item.more.text) { return item.more.action; }
        return item.reset.action;
    case panel::Kind::App:
    case panel::Kind::RestingApp: return &button == row.command() ? item.command.action : item.action;
    case panel::Kind::Command:
    case panel::Kind::Fact: return item.command.action;
    default: return {};
    }
}

/** The second click of a double click means nothing here, because the first one takes the button away or opens a list. */
bool takesOneClickOnly(const QAbstractButton& button)
{
    if (qobject_cast<const OptionButton*>(&button)) { return true; }
    if (const auto* tile = qobject_cast<const AppTile*>(&button)) { return tile->tile().isFolder(); }
    const PanelRow* row = rowAround(button);
    if (!row) { return false; }
    const panel::Verb verb = actionOf(*row, button).verb;
    const bool isList = row->item().kind == panel::Kind::Choice && verb == panel::Verb::None;
    return isList || verb == panel::Verb::Hide || verb == panel::Verb::Sleep || verb == panel::Verb::Show || verb == panel::Verb::RemoveProgram;
}

} // namespace

/** Notes in Facts what each call would do. What takes a while, or asks first, is not foretold. */
class Presses::Foretell : public HubActions
{
public:
    Foretell(Facts& facts, const QStringList& loaded) : m_facts(facts), m_loaded(loaded) {}
    bool isSure = true;

    void selectService(const QString& id) override
    {
        const auto found = std::ranges::find(m_facts.services, id, &Service::id);
        if (found != m_facts.services.end() && found->enabled) { m_facts.settings.activeServiceId = id; }
        else { isSure = false; }
    }
    void reorderServices(const QStringList& ids) override
    {
        std::ranges::stable_sort(m_facts.services, {}, [&](const Service& one) { const qsizetype at = ids.indexOf(one.id); return at < 0 ? ids.size() : at; });
    }
    void setFolders(const QList<Folder>&, const QStringList&) override { isSure = false; }
    QString saveService(const ServiceDraft&) override { isSure = false; return {}; }
    void removeService(const QString&, bool) override { isSure = false; }
    void setServiceEnabled(const QString& id, bool enabled) override
    {
        if (enabled) { change(id, [](Service& one) { one.enabled = true; }); }
        else { isSure = false; }                            // It may hold something, so it is asked first.
    }
    void setWhenUnused(const QString& id, WhenUnused way) override
    {
        change(id, [=](Service& one) { one.keepAlive = way == WhenUnused::StayAwake; one.shortChecks = way == WhenUnused::Check; });
    }
    void setServiceNotifications(const QString& id, const NotificationSettings& settings) override { change(id, [&](Service& one) { one.notifications = settings; }); }
    void setZoom(const QString& id, double factor) override { change(id, [=](Service& one) { one.zoom = factor; }); }
    void sleepService(const QString&) override { isSure = false; }
    void clearData(const QString&) override { isSure = false; }
    void resetPermissions(const QString&) override {}
    void openInBrowser(const QString&) override { ++m_facts.asked[u"links"_s]; }
    void sendTestAlert(const QString&) override {}
    void addProgram(const QString&) override {}
    void openProgram(const QString&) override {}            // Nothing of ours changes.
    void removeProgram(const QString&) override {}
    void reload(bool) override { page(u"reload"_s, m_facts.settings.activeServiceId); }
    void reloadService(const QString& id) override { page(u"reload"_s, id); }
    void startAfresh(const QString&) override { isSure = false; }
    void goBack() override { page(u"back"_s, m_facts.settings.activeServiceId); }
    void goForward() override { page(u"forward"_s, m_facts.settings.activeServiceId); }
    void goHome() override { isSure = false; }
    void find(const QString&, bool) override {}
    void openDevTools() override {}
    void changeSettings(const Settings& settings) override { m_facts.settings = settings; }
    void encryptSignIns(bool) override { isSure = false; }
    void askForPassphrase(PassphraseStep) override { isSure = false; }
    void enterDockMode() override { isSure = false; }
    void enterFullMode() override { isSure = false; }
    void checkForUpdates() override {}
    void openUpdatePage() override {}
    void installUpdate() override {}
    void restartForUpdate() override { isSure = false; }
    void quit() override { isSure = false; }

private:
    template <typename Edit> void change(const QString& id, Edit edit)
    {
        const auto found = std::ranges::find(m_facts.services, id, &Service::id);
        if (found != m_facts.services.end()) { edit(*found); }
    }
    void page(const QString& what, const QString& id)
    {
        if (m_loaded.contains(id)) { ++m_facts.asked[what + u' ' + id]; }
        else { isSure = false; }                            // Then a page is made first.
    }

    Facts& m_facts;
    const QStringList m_loaded;
};

Presses::Presses(std::function<HubApp*()> hub, const Pages& pages) : m_hub(std::move(hub)), m_pages(pages)
{
    m_clock.start();
}

Presses::Facts Presses::facts() const
{
    const HubApp& hub = *m_hub();
    Facts facts;
    facts.services = hub.config().config().services;
    for (Service& one : facts.services) { one.toldOfSleep = false; } // Changes by itself, when an app falls asleep.
    facts.settings = hub.config().config().settings;
    if (const MainWindow* window = hub.mainWindow())
    {
        facts.panel = window->isSidebarOpen();
        const FindBarView* bar = window->findChild<FindBarView*>();
        facts.find = bar && bar->isVisible() && bar->isEnabled();
    }
    const QHash<QString, int> asked = m_pages.asked();
    for (auto one = asked.cbegin(); one != asked.cend(); ++one)
    {
        // Loading is also how an app opens, and that is not what a press asks for.
        if (!one.key().startsWith("load "_L1)) { facts.asked.insert(one.key(), one.value()); }
    }
    facts.asked.insert(u"links"_s, m_links);
    return facts;
}

bool Presses::foresee(const QAbstractButton& button, Facts& facts) const
{
    const HubApp& hub = *m_hub();
    // One that has not shown anything yet is loaded, whatever one asks of it.
    QStringList loaded = m_pages.asked().isEmpty() ? QStringList() : hub.services().loadedIds();
    loaded.removeIf([&](const QString& id) { return hub.services().state(id).blank; });
    Foretell foretell(facts, loaded);
    // In a very narrow window the settings are in the place of the page, and close when somebody asks for it.
    const bool isCovered = hub.mainWindow() && hub.mainWindow()->isPageCovered();
    const auto asksForPage = [&] { facts.panel = facts.panel && !isCovered; };
    if (const PanelRow* row = rowAround(button))
    {
        const panel::Action action = actionOf(*row, button);
        if (action.verb == panel::Verb::None) { return true; }  // Opens a list of values: nothing changes.
        if (action.verb == panel::Verb::Open) { asksForPage(); }
        return panel::perform(action, hub.snapshot(), foretell) && foretell.isSure;
    }
    if (const auto* tile = qobject_cast<const AppTile*>(&button))
    {
        if (tile->tile().isProgram || tile->tile().isFolder()) { return true; } // Another program is asked for, or a folder opens. Nothing here changes.
        asksForPage();
        foretell.selectService(tile->id());
        return foretell.isSure;
    }
    const QString label = labelOf(button);
    const QWidget* window = button.window();
    if (partAround<RailView>(button) && (label == "Settings"_L1 || label == "Close the settings"_L1))
    {
        // In a wide window the settings remember it and the panel follows with the next drawing; a narrow one just does it.
        if (window->width() < theme::current().measure(NarrowWidth)) { facts.panel = !facts.panel; }
        else { facts.settings.sidebarCollapsed = !facts.settings.sidebarCollapsed; }
        return true;
    }
    if (!partAround<TitleBarView>(button) && !partAround<BubbleBarView>(button)) { return false; }
    if (label == "Back"_L1) { asksForPage(); foretell.goBack(); return foretell.isSure; }
    if (label == "Forward"_L1) { asksForPage(); foretell.goForward(); return foretell.isSure; }
    if (label == "Reload"_L1) { asksForPage(); foretell.reload(false); return foretell.isSure; }
    if (label == "Find in page"_L1) { asksForPage(); facts.find = !facts.find || isCovered; return true; }
    return false;
}

void Presses::watchSeries(const QWidget& receiver, const QMouseEvent& press)
{
    if (press.button() != Qt::LeftButton) { m_series = {}; return; } // After it a new row begins.
    const QStyleHints& hints = *QGuiApplication::styleHints();
    const QWidget* control = &receiver;
    while (control && !qobject_cast<const QAbstractButton*>(control) && !qobject_cast<const QMenu*>(control)) { control = control->isWindow() ? nullptr : control->parentWidget(); }
    const Messages* const messages = control && partAround<MessageStrip>(*control) ? control->window()->findChild<Messages*>() : nullptr;
    const Series now { control, control ? nameOf(control) : QString(), messages ? messages->text() : QString(), press.globalPosition().toPoint(), press.timestamp() };
    const QPoint way = now.place - m_series.place;
    const int near = hints.mouseDoubleClickDistance();
    // Not released: a menu has closed because of this press, and what lies behind it gets it now. Else it may well be of the same time.
    const bool isAgain = now.time == m_series.time && m_series.isDown;
    const bool goesOn = !isAgain && now.time - m_series.time < quint64(hints.mouseDoubleClickInterval()) && std::abs(way.x()) <= near && std::abs(way.y()) <= near;
    if (!goesOn) { m_series = now; return; }
    m_series.place = now.place;
    m_series.time = now.time;
    m_series.isDown = true;
    const bool isSame = control && now.message == m_series.message && (control == m_series.owner || now.name == m_series.name);
    m_series.isElsewhere = !m_series.name.isEmpty() && !isSame;
}

QString Presses::excuseForPress(const QAbstractButton& button, const QEvent& event, bool isTooEarly) const
{
    if (m_series.isElsewhere) { return u"the second click of a double click hit something else"_s; }
    if (isTooEarly) { return u"a question that has just come takes no press"_s; }
    if (event.type() == QEvent::MouseButtonDblClick && takesOneClickOnly(button)) { return u"second click of a double click"_s; }
    return {};
}

QString Presses::excuseForClick(const QAbstractButton& button, const Facts& wanted) const
{
    const PanelRow* row = rowAround(button);
    const qint64 now = m_clock.elapsed();
    if (row)
    {
        const auto before = [&](qint64 since) { return now - since < RowRestMs; };
        // In a new panel, after another look, a row takes presses at once if it is where it was in the old one.
        const bool isElsewhere = m_rowPlaces.value(row->item().id) != QRect(row->mapTo(row->window(), QPoint(0, 0)), row->size());
        if (before(m_rowsMovedAt) || before(m_rowTakenAt) || (before(m_panelNewAt) && isElsewhere)) { return u"rows have just moved"_s; }
        // The panel holds presses back from the moment it knows the new order. The rows themselves begin to move with the next
        // picture. In between only the panel's own animation tells it; those of a switch belong to its row and do not count.
        for (const QWidget* one = row; one; one = one->parentWidget())
        {
            if (!qobject_cast<const PanelView*>(one)) { continue; }
            const auto own = one->findChildren<QAbstractAnimation*>(Qt::FindDirectChildrenOnly);
            if (std::ranges::any_of(own, [](const QAbstractAnimation* any) { return any->state() == QAbstractAnimation::Running; })) { return u"rows have just moved"_s; }
        }
        if (before(m_settingsLedAt)) { return u"the panel was just led to the settings"_s; }
        if (button.hasFocus() && before(m_focusLedAt)) { return u"the keyboard was just led here"_s; }
    }
    if (wanted.asked.value(u"links"_s) > m_links && m_linksAt.size() >= MostLinks && now - m_linksAt.at(m_linksAt.size() - MostLinks) < LinksWithinMs) { return u"ten links in five seconds are enough"_s; }
    if (wanted.settings.launchAtLogin != facts().settings.launchAtLogin) { return u"start at login is for the standard profile only"_s; }
    return {};
}

void Presses::watchRows(const QObject* receiver, const QEvent* event)
{
    if (event->type() == QEvent::Move) { if (const auto* row = qobject_cast<const PanelRow*>(receiver); row && row->isVisible()) { m_rowsMovedAt = m_clock.elapsed(); } }
    else if (event->type() == QEvent::Show || event->type() == QEvent::Hide)
    {
        const auto* const panel = qobject_cast<const PanelView*>(receiver);
        if (!panel) { return; }
        if (event->type() == QEvent::Hide) { m_hasPanelLeft = true; return; }
        const bool isNew = m_panel != panel;
        // One that takes the place of another, with another look, knows where the rows were: the old one is destroyed on the spot and
        // cannot tell that it goes. One that is opened knows nothing, and for the first half second none of its rows takes a press.
        if (isNew && m_hasPanelLeft) { m_rowPlaces.clear(); }
        if (isNew) { m_panelNewAt = m_clock.elapsed(); }    // The same one again, with its window, takes presses at once.
        m_panel = panel;
        m_hasPanelLeft = false;
    }
    else if (event->type() == QEvent::FocusIn)
    {
        if (const auto* widget = qobject_cast<const QWidget*>(receiver); widget && rowAround(*widget)) { m_focusLedAt = m_clock.elapsed(); }
    }
}

void Presses::noteRows(const QWidget& window)
{
    if (m_clock.elapsed() - m_panelNewAt < RowRestMs) { return; } // What it takes the place of is noted already.
    m_rowPlaces.clear();
    for (const PanelRow* row : window.findChildren<PanelRow*>()) { if (row->isVisible()) { m_rowPlaces.insert(row->item().id, QRect(row->mapTo(&window, QPoint(0, 0)), row->size())); } }
}

/** boxes/InputHold.h: a question takes something only after it has been there for a while without anything coming. */
bool Presses::watchQuestions(const QObject* receiver, const QEvent* event)
{
    const auto* const widget = qobject_cast<const QWidget*>(receiver);
    const auto* const sheet = widget ? qobject_cast<const Sheet*>(widget->window()) : nullptr;
    // One that somebody has opened with a press of his own takes the next one at once. It has none.
    if (!sheet || std::ranges::none_of(sheet->children(), [](const QObject* one) { return dynamic_cast<const InputHold*>(one) != nullptr; })) { return false; }
    const qint64 now = InputTime::now();
    switch (event->type())
    {
    case QEvent::Show:
        if (widget == sheet) { m_unseen.insert(sheet); }
        [[fallthrough]];
    case QEvent::WindowActivate:
        if (widget == sheet)
        {
            m_quietSince.insert(sheet, now);
            m_unsure.remove(sheet);
        }
        return false;
    case QEvent::Paint:
        if (widget == sheet && m_unseen.remove(sheet)) { m_quietSince.insert(sheet, now); }
        return false;
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonRelease:
    case QEvent::MouseButtonDblClick:
    case QEvent::KeyPress:
    case QEvent::KeyRelease:
    case QEvent::Shortcut:
    {
        // What counts is when it was made.
        const qint64 made = InputTime::madeAt(*event);
        const qint64 since = m_quietSince.value(sheet, made - QuestionRestMs);
        if (made - since >= QuestionRestMs) { return false; }
        // So close to the end only the question itself knows whether it has taken it, and with that when it takes the next one.
        if (made - since >= QuestionRestMs - 2 * ClocksDifferMs) { m_unsure.insert(sheet); }
        m_quietSince.insert(sheet, std::max(since, made));
        return true;
    }
    default: return false;
    }
}

void Presses::watchPress(QAbstractButton& button, QEvent* event, bool isTooEarly, const std::function<bool()>& send, bool* result)
{
    ++m_tally.onButtons;
    const QString name = nameOf(&button);
    const QPointer<QAbstractButton> still(&button);
    const quint64 turn = ++m_turn;
    const bool wasDown = button.isDown();                   // Its question came to the front between a press and its release.
    *result = send();
    if (!still || m_turn != turn || !still->isVisible() || (wasDown && isTooEarly)) { return; }
    if (still->isDown())
    {
        // The rules work both ways: what they leave out must not be taken either.
        if (m_series.isElsewhere) { complain(u"press-wrong"_s, u"%1 took the second click of a double click that began on %2"_s.arg(name, m_series.name)); }
        else if (isTooEarly && !m_unsure.contains(still->window())) { complain(u"press-wrong"_s, u"%1 took a press although the question had just come"_s.arg(name)); }
        return;
    }
    if (const QString excuse = excuseForPress(*still, *event, isTooEarly); !excuse.isEmpty()) { ++m_tally.leftOut[excuse]; }
    else { complain(u"press-ignored"_s, u"%1 did not go down when it was pressed"_s.arg(name)); }
}

void Presses::watchClick(QAbstractButton& button, QEvent* event, const std::function<bool()>& send, bool* result)
{
    Q_UNUSED(event)
    const QString name = nameOf(&button);
    const Facts before = facts();
    Facts wanted = before;
    const bool sure = foresee(button, wanted);
    const PanelRow* row = rowAround(button);
    const panel::Verb verb = row ? actionOf(*row, button).verb : panel::Verb::None;
    const QString app = row ? actionOf(*row, button).app : QString(); // The row may belong to another one afterwards.

    const QPointer<QAbstractButton> still(&button);
    int clicks = 0;
    const QMetaObject::Connection counts = QObject::connect(&button, &QAbstractButton::clicked, qApp, [&clicks] { ++clicks; });
    const quint64 turn = ++m_turn;
    forgetSince();
    if (name.contains("/Restart"_L1) || name.endsWith("/Encrypt"_L1) || name.endsWith("/Stop encrypting"_L1)) { m_closeAsked = true; }
    *result = send();
    QObject::disconnect(counts);
    if (clicks == 0 || !m_hub()) { return; }
    if (m_turn != turn) { return; }                         // A menu or a question ran a loop of its own in there.
    m_tally.clicks += clicks;
    if (name.endsWith("/Go to the settings"_L1)) { m_settingsLedAt = m_clock.elapsed(); }
    if (clicks > 1) { complain(u"clicked-twice"_s, u"%1 said %2 clicks for one"_s.arg(name).arg(clicks)); }

    if (sure)
    {
        const Facts after = facts();
        if (after == wanted && wanted == before) { ++m_tally.same; }
        else if (after == wanted)
        {
            ++m_tally.jobs;
            ++m_tally.jobsOf[name];
        }
        else
        {
            const QString excuse = after == before && still ? excuseForClick(*still, wanted) : QString();
            if (!excuse.isEmpty()) { ++m_tally.leftOut[excuse]; }
            else
            {
                QStringList why;
                if (const QString text = changes(wanted, after); !text.isEmpty()) { why.append(text); }
                if (after.panel != wanted.panel) { why.append(u"the panel is %1"_s.arg(after.panel ? u"open"_s : u"closed"_s)); }
                if (after.find != wanted.find) { why.append(u"the find bar is %1"_s.arg(after.find ? u"open"_s : u"closed"_s)); }
                for (const QString& key : wanted.asked.keys() + after.asked.keys())
                {
                    const QString text = u"%1: %2 times and not %3"_s.arg(key).arg(after.asked.value(key) - before.asked.value(key)).arg(wanted.asked.value(key) - before.asked.value(key));
                    if (after.asked.value(key) != wanted.asked.value(key) && !why.contains(text)) { why.append(text); }
                }
                complain(after == before ? u"press-lost"_s : u"press-wrong"_s, name + u": "_s + why.join(u"; "_s));
            }
        }
    }
    if (sure && m_remembers)
    {
        m_since = facts();
        m_sinceWhat = name;
    }
    if (verb == panel::Verb::Hide) { hidesLater(app); }
    if (verb == panel::Verb::Sleep || verb == panel::Verb::Show || verb == panel::Verb::Hide || verb == panel::Verb::ResetPermissions || verb == panel::Verb::RemoveProgram) { m_rowTakenAt = m_clock.elapsed(); }
}

QString Presses::changes(const Facts& wanted, const Facts& found)
{
    HubConfig left, right;
    left.services = wanted.services;
    left.settings = wanted.settings;
    right.services = found.services;
    right.settings = found.settings;
    return differences(left, right);
}

/** What HubApp::hideNow() does, and the selection goes on to the first app. */
void Presses::hide(Facts& facts, const QString& app)
{
    const auto found = std::ranges::find(facts.services, app, &Service::id);
    if (found == facts.services.end() || !found->enabled) { return; }
    found->enabled = false;
    if (facts.settings.activeServiceId != app) { return; }
    const auto first = std::ranges::find(facts.services, true, &Service::enabled);
    facts.settings.activeServiceId = first == facts.services.end() ? QString() : first->id;
}

void Presses::compareSince()
{
    if ((!m_since && m_hiding.isEmpty()) || !m_hub()) { return; }
    const Facts now = facts();
    m_hiding.removeIf([&](const QString& app)
    {
        const auto found = std::ranges::find(now.services, app, &Service::id);
        if (found != now.services.end() && found->enabled) { return false; }
        if (m_since) { hide(*m_since, app); }
        return true;
    });
    if (!m_since) { return; }
    QStringList why;
    if (const QString text = changes(*m_since, now); !text.isEmpty()) { why.append(text); }
    for (auto one = now.asked.cbegin(); one != now.asked.cend(); ++one)
    {
        if (const int more = one.value() - m_since->asked.value(one.key()); more != 0) { why.append(u"%1: %2 times more"_s.arg(one.key()).arg(more)); }
    }
    if (!why.isEmpty()) { complain(u"press-wrong"_s, u"A moment after the press on %1, by itself: %2"_s.arg(m_sinceWhat, why.join(u"; "_s))); }
    m_since.reset();
}

bool Presses::deliver(QObject* receiver, QEvent* event, const std::function<bool()>& send)
{
    watchRows(receiver, event);
    const bool isTooEarly = watchQuestions(receiver, event);
    const QEvent::Type type = event->type();
    if ((type == QEvent::Show || type == QEvent::Hide) && receiver->isWidgetType() && static_cast<const QWidget*>(receiver)->isWindow()) { ++m_tally.windowsChanged; }
    if (type == QEvent::Close && qobject_cast<const MainWindow*>(receiver)) { m_closeAsked = true; }
    const bool isPress = type == QEvent::MouseButtonPress || type == QEvent::MouseButtonDblClick;
    const bool isEnd = type == QEvent::MouseButtonRelease || type == QEvent::KeyPress || type == QEvent::KeyRelease || type == QEvent::Timer;
    if (receiver->isWindowType() && event->spontaneous() && (isPress || type == QEvent::KeyPress || type == QEvent::Wheel))
    {
        compareSince();
        forgetSince();
    }
    if (!isPress && !isEnd) { return send(); }
    if (isPress && receiver->isWidgetType()) { noteRows(*static_cast<const QWidget*>(receiver)->window()); }
    if (type == QEvent::MouseButtonRelease && receiver->isWidgetType() && static_cast<const QMouseEvent*>(event)->button() == Qt::LeftButton) { m_series.isDown = false; }
    if (isPress && receiver->isWidgetType()) { watchSeries(*static_cast<const QWidget*>(receiver), *static_cast<const QMouseEvent*>(event)); }
    // The system's second press of a double click is a press as well; Qt adds an event of its own to it.
    if (type == QEvent::MouseButtonPress && receiver->isWindowType() && event->spontaneous() && static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) { ++m_tally.arrived; }

    auto* const button = qobject_cast<QAbstractButton*>(receiver);
    if (!button || !m_hub() || !takesPresses(*button) || (type == QEvent::Timer && !button->isDown())) { return send(); }
    // What is in a page is the page's own business.
    if (const PageArea* area = partAround<PageArea>(*button); area && area->page() && area->page()->isAncestorOf(button)) { return send(); }
    bool result = false;
    if (!isPress) { watchClick(*button, event, send, &result); }
    else if (static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) { watchPress(*button, event, isTooEarly, send, &result); }
    else { return send(); }
    return result;
}

void Presses::watchTyping(QWidget* field)
{
    QObject::disconnect(m_typing);
    m_typesInto = field;
    m_typesIn = field ? field->window() : nullptr;
    m_typesName = nameOf(field);
    if (!field) { return; }
    m_typing = QObject::connect(qApp, &QApplication::focusChanged, qApp, [this](QWidget*, const QWidget* now)
    {
        const QWidget* const from = m_typesInto;
        // A field that goes away, or a window that comes in front, takes the keyboard for a reason.
        if (!from || now == from || !from->isVisible() || !from->isEnabled() || !from->window()->isActiveWindow()) { return; }
        if (QApplication::activePopupWidget() || (QApplication::activeModalWidget() && QApplication::activeModalWidget() != from->window())) { return; }
        // The program goes from one of its windows to the other, and the page with it.
        const HubApp* const hub = m_hub();
        const QString kind = windowKind(from->window());
        if (!hub || from->window() != m_typesIn || (kind == "bubble"_L1 && hub->config().config().settings.windowMode == WindowMode::Full) || (kind == "main"_L1 && hub->config().config().settings.windowMode == WindowMode::Dock)) { return; }
        // With another look a window is made anew, and the new field has the keyboard before the next key comes.
        QTimer::singleShot(0, qApp, [this, field = QPointer<const QWidget>(from), name = m_typesName, to = now ? nameOf(now) : u"nobody"_s]
        {
            if (!m_typesIn || name != m_typesName) { return; }
            if (isOfPage(name) && (!field || !field->isVisible())) { return; } // The page has gone, and its field with it.
            QWidget* const has = QApplication::focusWidget();
            if (nameOf(has) == name) { m_typesInto = has; }
            else { complain(u"focus-jumped"_s, u"While somebody typed into %1 the keyboard went to %2"_s.arg(name, to)); }
        });
        m_typesInto.clear();
    });
}

Presses::Tally Presses::take()
{
    return std::exchange(m_tally, {});
}

QList<Complaint> Presses::takeComplaints()
{
    return std::exchange(m_complaints, {});
}

} // namespace stress
