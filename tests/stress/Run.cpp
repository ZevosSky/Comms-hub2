/**
 * @file Run.cpp
 * @brief See Run.h.
 *
 * Complaints of its own: "blocked", "restless", "no-way-back", "in-the-way", "press-not-arrived", "switch-parity", "more-memory", "page-left",
 * "quit-unasked", "no-quit".
 */
#include "Run.h"

#include "Actions.h"
#include "Checks.h"
#include "Controls.h"
#include "PaintChecks.h"
#include "Tour.h"
#include "WayHome.h"

#include "app/HubApp.h"
#include "boxes/Box.h"
#include "core/ConfigStore.h"
#include "core/Geometry.h"
#include "core/ServiceManager.h"
#include "ui/ThemeHost.h"
#include "ui/Windows.h"
#include "ui/controls/Rows.h"

#include <QAbstractAnimation>
#include <QApplication>
#include <QClipboard>
#include <QInputMethodEvent>
#include <QJsonArray>
#include <QPixmapCache>
#include <QPushButton>
#include <QThread>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <utility>

using namespace Qt::StringLiterals;
using namespace hub;

namespace stress
{

namespace
{

constexpr int RestMs = 6000;                                ///< So long may it take until nothing moves any more.
constexpr int SettleMs = 2500;                              ///< So long may something be wrong before it counts.
constexpr int PressesHome = 25;
constexpr int QuitMs = 15000;
constexpr int LateMs = 600;                                ///< When no press has come for so long, no more will come.
constexpr int FastestSeenMs = 15;                           ///< Presses closer than this do not all get through a window manager of X11.
constexpr qint64 HeapMayGrow = 3 * 1024 * 1024;
constexpr QSize HomeSize(1280, 800);
constexpr int FitTries = 3;

QString placeOf(const QRect& rect) { return u"%1,%2 %3x%4"_s.arg(rect.x()).arg(rect.y()).arg(rect.width()).arg(rect.height()); }

/** Helps to judge whatever has to do with time. */
QString howBusy()
{
#ifdef Q_OS_LINUX
    double busy = 0;
    if (getloadavg(&busy, 1) == 1) { return u". The computer has %1 things to do at once and %2 processors"_s.arg(busy, 0, 'f', 1).arg(QThread::idealThreadCount()); }
#endif
    return {};
}

QJsonArray toJson(const QList<Complaint>& complaints)
{
    QJsonArray list;
    for (const Complaint& one : complaints) { list.append(QJsonObject { { "rule"_L1, one.rule }, { "text"_L1, one.text } }); }
    return list;
}

/** Those of `first` whose rule is broken in `second` as well. */
QList<Complaint> inBoth(QList<Complaint> first, const QList<Complaint>& second)
{
    first.removeIf([&](const Complaint& one) { return std::ranges::find(second, one.rule, &Complaint::rule) == second.end(); });
    return first;
}

QString namesOnScreen()
{
    QStringList names;
    for (const Control& control : controlsOnScreen()) { names.append(control.name); }
    return names.join(u", "_s);
}

QString whatMoves()
{
    QStringList names;
    for (const QWidget* window : QApplication::topLevelWidgets())
    {
        for (const auto* one : window->findChildren<QAbstractAnimation*>())
        {
            if (one->state() == QAbstractAnimation::Running && window->isVisible()) { names.append(nameOf(qobject_cast<const QWidget*>(one->parent()))); }
        }
    }
    return names.join(u", "_s);
}

} // namespace

Run::Run(RunOptions options, double* textScale) : m_options(std::move(options)), m_textScale(textScale), m_dice(m_options.seed) {}

Run::~Run() = default;

bool Run::prepare(QString* problem)
{
    if (!m_trace.open(m_options.folder)) { *problem = u"%1 cannot be written"_s.arg(m_options.folder); return false; }
    m_pages = m_options.web ? makeWebPages(problem) : makeFakePages();
    if (!m_pages) { return false; }
    std::unique_ptr<Input> input = m_options.system ? Input::ofSystem(problem) : Input::inProcess();
    if (!input) { return false; }
    m_player = std::make_unique<Player>(std::move(input));
    m_presses = std::make_unique<Presses>([this] { return hub(); }, *m_pages);
    m_life = std::make_unique<Life>(m_options.folder, *m_pages, m_options.isEncrypted, [this] { m_presses->linkOpened(); });
    m_world = std::make_unique<World>(Reach { .hub = [this] { return hub(); }, .pages = m_pages.get(), .textScale = m_textScale, .dataFolder = m_life->dataFolder(), .ownScreen = m_options.ownScreen });
    const auto& themes = ThemeHost::table();
    const QString theme = m_options.theme.isEmpty() ? themes.at(size_t(m_options.seed / 2) % themes.size()).id : m_options.theme;
    const bool dark = m_options.dark.value_or(m_options.seed % 2 == 1);
    const bool update = m_options.update.value_or(m_options.seed % 3 == 1);
    m_life->writeSettings(theme, dark);
    if (update) { m_life->offerUpdate(); }
    m_trace.head({ { "seed"_L1, QString::number(m_options.seed) }, { "steps"_L1, m_options.steps }, { "pages"_L1, m_options.web ? u"web"_s : u"fake"_s }, { "input"_L1, m_player->input().name() }, { "theme"_L1, theme },
                   { "dark"_L1, dark }, { "update"_L1, update }, { "platform"_L1, QGuiApplication::platformName() }, { "qt"_L1, QString::fromLatin1(qVersion()) }, { "blockedMs"_L1, m_options.blockedMs } });
    return true;
}

int Run::exec()
{
    m_clock.start();
    m_watch = std::make_unique<LoopWatch>(m_options.hangMs, [this](int milliseconds)
    {
        m_trace.hang(milliseconds);
        std::fprintf(stderr, "hang: no answer for %d ms in step %d\n", milliseconds, m_step);
        std::fflush(stderr);
        std::abort();                                       // With what a debugger or the sanitizer has to say about it.
    });
    QString problem;
    QList<Complaint> atTheEnds;
    if (!m_life->begin(&problem))
    {
        std::fprintf(stderr, "%s\n", qPrintable(problem));
        return 1;
    }
    Task task = run();
    QTimer::singleShot(0, this, [&task] { task.start(); });
    for (;;)
    {
        QCoreApplication::exec();
        if (m_over && m_atQuit.complaints.isEmpty()) { m_atQuit.notes.append(u"it went after %1 ms"_s.arg(m_toldToQuit.elapsed())); }
        QList<Complaint> found = m_life->end();
        if (!m_presses->takeCloseAsked() && !m_over && !m_world->takeQuitAsked()) { found.append({ u"quit-unasked"_s, u"The program ended and nobody had asked for it"_s }); }
        if (m_over)
        {
            // The last step ends with the program.
            m_atQuit.complaints += found;
            write({ .number = m_step, .action = u"quit"_s }, m_atQuit);
            break;
        }
        for (const Complaint& one : std::as_const(found)) { std::printf("step %-5d %-18s %s\n", m_step, qPrintable(one.rule), qPrintable(one.text)); }
        atTheEnds += found;
        m_presses->forgetHiding();
        m_home.reset();
        m_heaps.clear();
        m_known.clear();
        if (!m_life->begin(&problem)) { atTheEnds.append({ u"no-start"_s, problem }); break; }
        // Nobody can have moved it yet, and where it was saved may have been too large or on a larger screen.
        for (const Complaint& one : lookAtPlace(*hub(), u"At a new start after step %1"_s.arg(m_step)))
        {
            std::printf("step %-5d %-18s %s\n", m_step, qPrintable(one.rule), qPrintable(one.text));
            atTheEnds.append(one);
        }
    }
    m_watch.reset();
    m_complaints += int(atTheEnds.size());
    m_trace.head({ { "ended"_L1, true }, { "steps"_L1, m_step }, { "lives"_L1, m_life->count() }, { "seconds"_L1, m_clock.elapsed() / 1000 }, { "complaints"_L1, toJson(atTheEnds) } });
    std::printf("seed %llu: %d steps, %d lives, %lld s, %d complaints\n", qulonglong(m_options.seed), m_step, m_life->count(), qlonglong(m_clock.elapsed() / 1000), m_complaints);
    std::fflush(stdout);
    return m_complaints;
}

bool Run::goesOn() const
{
    if (m_options.tour) { return true; }
    if (!m_options.script.isEmpty()) { return m_step < int(m_options.script.size()); }
    return m_step < m_options.steps && (m_options.seconds == 0 || m_clock.elapsed() < m_options.seconds * 1000LL);
}

// ------------------------------------------------------------------------------------------------------------- the run

Task Run::run()
{
    co_await Pause { 600 };
    QList<Complaint> atFirst = hub() ? lookAtPlace(*hub(), u"At the first start"_s, 0) : QList<Complaint>();
    Actions actions(m_dice, *m_world);
    Tour tour(m_options.count, m_options.every);
    while (goesOn())
    {
        while (!hub() || m_life->isEnding()) { co_await Pause { 20 }; } // Between two lives.
        Step step;
        {
            const LoopWatch::OwnWork own(*m_watch);
            if (m_options.tour)
            {
                const std::optional<Step> next = tour.next(m_step + 1);
                if (!next) { break; }
                step = *next;
            }
            else { step = m_options.script.isEmpty() ? actions.draw(m_step + 1) : m_options.script.at(m_step); }
        }
        ++m_step;
        Findings findings;
        co_await play(step, findings);
        findings.complaints += std::exchange(atFirst, {});
        write(step, findings);
    }
    co_await quit();
}

Task Run::play(Step step, Findings& findings)
{
    co_await Pause { step.pause };
    QList<Beat> beats;
    QString hit;
    std::optional<bool> switchBefore;
    QRect windowBefore;
    {
        const LoopWatch::OwnWork own(*m_watch);
        const bool isThere = Actions::aim(step);
        if (!isThere && step.first.point.isNull() && m_options.tour) { findings.notes.append(u"It is out of sight now"_s); }
        else if (!isThere && step.first.point.isNull()) { findings.complaints.append({ u"no-control"_s, u"There is no %1 to press. There are: %2"_s.arg(step.first.control, namesOnScreen()) }); }
        else { beats = Actions::beats(step); }
        QJsonObject before = toJson(stateOf(hub(), *m_pages));
        if (!beats.isEmpty() && beats.constFirst().kind == Beat::Kind::Move) { hit = nameAt(step.first.point); }
        if (!hit.isEmpty()) { before.insert("hit"_L1, hit); }
        if (const QString other = under(step.first.point); !beats.isEmpty() && !other.isEmpty()) { before.insert("stranger"_L1, other); }
        if (const QString other = under(step.second.point); !beats.isEmpty() && !other.isEmpty()) { before.insert("strangerAtSecond"_L1, other); }
        m_trace.begin(step, m_clock.elapsed(), before);
        if (step.action == "spam"_L1)
        {
            const std::optional<Control> control = findControl(hit);
            const auto* row = control ? qobject_cast<const SwitchRow*>(control->widget.data()) : nullptr;
            if (row) { switchBefore = row->isChecked(); }
            if (const QWidget* window = QApplication::topLevelAt(step.first.point)) { windowBefore = window->geometry(); }
        }
        if (step.action == "paste"_L1) { QGuiApplication::clipboard()->setText(step.text); }
        (void)m_presses->take();
        (void)m_watch->takeLongest();
    }

    if (step.action == "home"_L1) { co_await goHome(findings); co_return; }
    if (step.action == "rest"_L1)
    {
        m_player->play(beats);
        co_await untilRest(findings);
        co_await check(findings);
        co_return;
    }

    QElapsedTimer since;
    since.start();
    if (!step.event.isEmpty()) { QTimer::singleShot(step.after, this, [this, step] { happen(step); }); }
    // A page of WebView2 is a window of another program. A shortcut that is pressed on it comes back a moment later, also after the press that
    // followed it, and would count as a second effect of that press, or of one before all these keys.
    const bool isHeardLate = !step.keys.isEmpty() && QGuiApplication::platformName() == "windows"_L1;
    if (isHeardLate)
    {
        m_presses->compareSince();
        m_presses->rememberPresses(false);
    }
    if (!beats.isEmpty()) { m_player->play(beats); }
    const bool types = step.action == "type"_L1;
    bool isWatched = false;
    while (m_player->isPlaying() || since.elapsed() <= step.after)
    {
        co_await Pause { 5 };
        // The click that begins has given a field the keyboard by now. It has to stay there until the last letter.
        if (types && !isWatched && since.elapsed() > 70 && m_player->isPlaying())
        {
            isWatched = true;
            const QWidget* focus = QApplication::focusWidget();
            if (focus && focus->testAttribute(Qt::WA_InputMethodEnabled)) { m_presses->watchTyping(QApplication::focusWidget()); }
        }
    }
    m_presses->watchTyping(nullptr);
    if (isHeardLate) { m_presses->rememberPresses(true); }
    if (step.action == "compose"_L1) { compose(step.text); }
    co_await Pause { 1 };

    if (step.action == "spam"_L1)
    {
        co_await Pause { 80 };                              // Until it is drawn.
        // On a busy computer the last ones are still on their way.
        QElapsedTimer quiet;
        quiet.start();
        for (int seen = 0; hub() && !m_life->isEnding() && m_presses->tally().arrived < step.count && quiet.elapsed() < LateMs;)
        {
            if (const int now = m_presses->tally().arrived; now != seen)
            {
                seen = now;
                quiet.restart();
            }
            co_await Pause { 10 };
        }
        const QWidget* window = QApplication::topLevelAt(step.first.point);
        const int arrived = m_presses->tally().arrived;
        const QWidget* modal = QApplication::activeModalWidget();
        // A page of WebView2 is a window of another program: what is pressed on it never comes past here.
        const bool isForeign = QGuiApplication::platformName() == "windows"_L1 && hit.endsWith("/page"_L1);
        // Only while the windows stayed as they were: a press beside them, or on one behind a question, goes to nobody.
        if (window && !isForeign && (!modal || modal == window) && window->geometry() == windowBefore && m_presses->tally().windowsChanged == 0 && step.button == 1 && step.event.isEmpty() && arrived < step.count && hub() && !m_life->isEnding() && nameAt(step.first.point) == hit)
        {
            const int lost = step.count - arrived;
            const QString text = u"%1 of %2 presses on %3 came to no window"_s.arg(lost).arg(step.count).arg(hit);
            // An X11 window manager looks at every press first, and of a hundred a second it loses one now and then: a plain
            // program such as xev misses them as well, and without a window manager none is missing.
            const bool isByDesktop = QGuiApplication::platformName() == "xcb"_L1 && step.every < FastestSeenMs && lost * 20 <= step.count;
            if (isByDesktop) { findings.notes.append(u"the desktop lost presses: "_s + text); }
            else { findings.complaints.append({ u"press-not-arrived"_s, text + howBusy() }); }
        }
        spamEnds(step, hit, switchBefore, findings);
    }
}

/** After N presses the switch is where N presses bring it. Those that were left out have been counted by their rule. */
void Run::spamEnds(const Step& step, const QString& hit, std::optional<bool> before, Findings& findings)
{
    const std::optional<Control> control = before && step.event.isEmpty() ? findControl(hit) : std::nullopt;
    const auto* row = control ? qobject_cast<const SwitchRow*>(control->widget.data()) : nullptr;
    const Presses::Tally& tally = m_presses->tally();
    if (!row || tally.jobsOf.value(hit) != tally.jobs) { return; }
    // In a dialog nothing is saved yet, so there each click counts.
    const bool isForetold = tally.jobs + tally.same > 0 || !tally.leftOut.isEmpty();
    const int turns = isForetold ? tally.jobs : tally.clicks;
    const bool wanted = *before != (turns % 2 == 1);
    if (row->isChecked() != wanted) { findings.complaints.append({ u"switch-parity"_s, u"%1 was switched %2 times and is now %3"_s.arg(hit).arg(turns).arg(row->isChecked() ? u"on"_s : u"off"_s) }); }
}

void Run::happen(const Step& step)
{
    // For these two other programs are started, which takes the driver's time and not the program's.
    std::optional<LoopWatch::OwnWork> own;
    if (step.event == "screen size"_L1 || step.event == "second start"_L1) { own.emplace(*m_watch); }
    m_presses->compareSince();
    m_presses->forgetSince();
    if (step.event == "hide app"_L1) { m_presses->hidesLater(step.app); }
    m_world->happen(step.event, step.app, step.value);
}

/** As an input method does it, with characters that no key has. */
void Run::compose(const QString& text)
{
    QObject* const field = QGuiApplication::focusObject();
    if (!field) { return; }
    QInputMethodEvent begins(text.left(20), {});
    QCoreApplication::sendEvent(field, &begins);
    QInputMethodEvent ends;
    ends.setCommitString(text);
    if (QGuiApplication::focusObject() == field) { QCoreApplication::sendEvent(field, &ends); }
}

// ------------------------------------------------------------------------------------------------------ rest and checks

Task Run::untilRest(Findings& findings)
{
    QElapsedTimer since;
    since.start();
    int still = 0;
    while (hub() && !m_life->isEnding() && still < 4)
    {
        co_await Pause { 20 };
        if (!hub()) { co_return; }
        still = isAtRest(*hub()) && !m_player->isPlaying() ? still + 1 : 0;
        if (since.elapsed() < RestMs) { continue; }
        const QStringList loaded = hub()->services().loadedIds();
        const bool loads = std::ranges::any_of(loaded, [this](const QString& id) { return hub()->services().state(id).status == ServiceStatus::Loading; });
        if (!loads) { findings.complaints.append({ u"restless"_s, u"Still moving after %1 ms: %2"_s.arg(since.elapsed()).arg(whatMoves()) }); }
        co_return;
    }
}

Task Run::check(Findings& findings)
{
    if (!hub() || m_life->isEnding()) { co_return; }
    m_presses->compareSince();
    const auto look = [this]
    {
        const LoopWatch::OwnWork own(*m_watch);
        return lookAround(*hub(), stateOf(hub(), *m_pages), m_player->input());
    };
    QList<Complaint> wrong = look();
    QElapsedTimer since;
    since.start();
    while (!wrong.isEmpty() && since.elapsed() < SettleMs)
    {
        co_await Pause { 100 };
        if (!hub() || m_life->isEnding()) { co_return; }
        wrong = inBoth(wrong, look());
    }
    findings.complaints += wrong;

    if (!isAtRest(*hub()) || QApplication::mouseButtons() != Qt::NoButton || QApplication::activePopupWidget()) { co_return; }
    PaintReport report;
    for (int i = 0; i < 3; ++i)
    {
        {
            const LoopWatch::OwnWork own(*m_watch);
            report = lookAtPaint(*hub(), m_player->input());
        }
        if (report.complaints.isEmpty()) { co_return; }
        co_await Pause { 400 };
        if (!hub() || m_life->isEnding()) { co_return; }
    }
    findings.complaints += report.complaints;
    keep(findings, report.evidence);
}

// ---------------------------------------------------------------------------------------------------------------- home

Task Run::goHome(Findings& findings)
{
    {
        const LoopWatch::OwnWork own(*m_watch);
        m_world->calm();
    }
    co_await untilRest(findings);
    // The menu of a desktop, for example, which a press beside the window has opened.
    if (!m_player->input().grabbed().isEmpty())
    {
        findings.notes.append(u"Esc"_s);
        m_player->play(Actions::beats(Step { .action = u"keys"_s, .keys = { u"Esc"_s } }));
        while (m_player->isPlaying()) { co_await Pause { 5 }; }
        co_await Pause { 200 };
    }
    bool isHome = false;
    QString last;
    int told = 0;                                           // Presses that were for the program, and events.
    QString inTheWay;                                       // The window of another program that got the others.
    for (int i = 0; told < PressesHome && i < 2 * PressesHome && hub() && !m_life->isEnding(); ++i)
    {
        co_await fetchBack(findings);
        if (!hub() || m_life->isEnding()) { break; }
        std::optional<Step> step;
        {
            const LoopWatch::OwnWork own(*m_watch);
            const State state = stateOf(hub(), *m_pages);
            step = nextStepHome(*hub(), state, m_player->input());
            last = QString::fromUtf8(QJsonDocument(toJson(state)).toJson(QJsonDocument::Compact));
        }
        if (!step) { isHome = true; break; }
        const QString other = under(step->first.point);
        findings.notes.append(step->event + step->first.control + step->keys.join(u' ') + (other.isEmpty() ? QString() : u" under "_s + other));
        co_await Pause { step->pause };
        if (!hub() || m_life->isEnding()) { break; }
        // Where another program's window lies nothing is pressed, see pressOn(). A key still goes to whoever has the keyboard.
        const std::optional<ScreenWindow> hears = step->keys.isEmpty() ? std::nullopt : m_player->input().strangerInFront();
        if (hears) { inTheWay = hears->told(); }
        else { ++told; }
        const int arrived = m_presses->tally().arrived;
        if (!step->event.isEmpty()) { happen(*step); }
        else
        {
            m_player->play(Actions::beats(*step));
            while (m_player->isPlaying()) { co_await Pause { 5 }; }
            // The hand goes off again: the arrow in the rail lies on the first app until the pointer has left it (RailScroll::More).
            if (step->action == "click"_L1) { m_player->play({ Beat { .kind = Beat::Kind::Move, .point = QGuiApplication::primaryScreen()->geometry().center() } }); }
            while (m_player->isPlaying()) { co_await Pause { 5 }; }
        }
        co_await Pause { 60 };
        co_await untilRest(findings);
        if (step->action == "click"_L1 && m_presses->tally().arrived == arrived) { findings.notes.last() += u", did not arrive"_s; }
    }
    if (!hub() || m_life->isEnding()) { co_return; }
    const QString lastNotes = findings.notes.last(std::min(3, int(findings.notes.size()))).join(u", "_s);
    // Only what the program was told counts against it.
    if (!isHome && told < PressesHome) { findings.complaints.append({ u"in-the-way"_s, u"%1 has the keyboard and does not give it back, so nobody knows whether there is a way home (%2): %3"_s.arg(inTheWay, lastNotes, last) }); }
    else if (!isHome) { findings.complaints.append({ u"no-way-back"_s, u"After %1 presses (%2) still not at home: %3"_s.arg(told).arg(lastNotes, last) }); }
    if (!isHome)
    {
        {
            const LoopWatch::OwnWork own(*m_watch);
            look(findings);
        }
        // By force, so that the next steps begin from something sensible. There is nothing to count then.
        hub()->enterFullMode();
        co_await Pause { SettleMs };
        co_await untilRest(findings);
    }
    if (const QString grabbed = m_player->input().grabbed(); isHome && !grabbed.isEmpty()) { findings.complaints.append({ u"grab-left"_s, u"At home and at rest, and some program still holds "_s + grabbed }); }
    co_await check(findings);
    co_await countAtHome(findings, isHome);
}

/** A press beside our window may have opened something of another program, and that lies over ours now. A user gets his own window back. */
Task Run::fetchBack(Findings& findings)
{
    const std::optional<ScreenWindow> other = m_player->input().strangerInFront();
    const MainWindow* const main = hub() ? hub()->mainWindow() : nullptr;
    const QWidget* const question = QApplication::activeModalWidget();
    const QWidget* const window = question ? question : main;
    if (!other || !window || !window->isVisible() || window->isMinimized() || !window->windowHandle()) { co_return; }
    findings.notes.append(u"fetched from behind "_s + other->told());
    m_player->input().fetch(*window->windowHandle());
    co_await Pause { 200 };
}

/** Brings every setting back as well, so that the counts are of the same thing each time. */
Task Run::countAtHome(Findings& findings, bool isHome)
{
    if (!hub() || m_life->isEnding()) { co_return; }
    HubConfig start = m_life->startSettings();
    start.settings.readyUpdate = hub()->config().config().settings.readyUpdate; // Not a setting: what the user has heard already.
    m_presses->forgetSince();
    m_presses->forgetHiding();
    // The outside of the window stays as it is when the program changes to its own frame, so then it is still beside the taskbar.
    const bool isOtherFrame = hub()->config().config().settings.systemTitleBar != start.settings.systemTitleBar;
    const QString before = isOtherFrame && isBesideTaskbar(*hub()).value_or(false) ? placeOf(hub()->mainWindow()->frameGeometry()) : QString();
    hub()->changeSettings(start.settings);
    // An app with an unsent message or a call does not fall asleep, not even when told to. One that is hidden has no page.
    HubConfig alone = start;
    for (Service& service : alone.services) { service.enabled = service.id == start.settings.activeServiceId; }
    hub()->config().update([&](HubConfig& config) { config = alone; });
    hub()->config().update([&](HubConfig& config) { config = start; });
    hub()->goHome();                                        // Its page may be somewhere else by now, and says so.
    if (MainWindow* window = hub()->mainWindow()) { window->showNormal(); }
    co_await fitIntoScreen(findings, before);
    if (!hub() || m_life->isEnding()) { co_return; }
    // Written a moment after the last change, and the place of a window counts as one.
    QList<Complaint> file = lookAtSettingsFile(hub()->config().config(), m_life->dataFolder());
    for (int i = 0; i < SettleMs / 100 && !file.isEmpty(); ++i)
    {
        co_await Pause { 100 };
        if (!hub() || m_life->isEnding()) { co_return; }
        file = lookAtSettingsFile(hub()->config().config(), m_life->dataFolder());
    }
    findings.complaints += file;

    // The figures of memory have a line of their own as soon as there are any.
    const auto hasFigures = [this, id = start.settings.activeServiceId]
    {
        const HubSnapshot facts = hub()->snapshot();
        const ServiceRow* const row = facts.find(id);
        return facts.totalMemoryBytes > 0 && row && row->memoryBytes > 0;
    };
    for (int i = 0; i < 40 && !hasFigures(); ++i)
    {
        co_await Pause { 250 };
        if (!hub() || m_life->isEnding()) { co_return; }
    }
    if (!isHome) { co_return; }
    // Timers for something that is over soon, such as a message, may need a moment.
    QList<Complaint> more;
    for (int i = 0; i < 24; ++i)
    {
        QPixmapCache::clear();
        const Census now = census(hub());
        if (i == 0) { m_heaps.append(now.heap); }
        m_heaps.last() = std::min(m_heaps.constLast(), now.heap);
        if (!m_home && i >= 10) { m_home = now; }
        if (m_home) { more = compare(*m_home, now); }
        if (m_home && more.isEmpty()) { break; }
        co_await Pause { 500 };
        if (!hub() || m_life->isEnding()) { co_return; }
    }
    findings.complaints += more;
    findings.notes.append(u"heap %1 KB"_s.arg(m_heaps.constLast() / 1024));
    const int pages = m_pages->alive();
    if (pages > hub()->services().loadedIds().size()) { findings.complaints.append({ u"page-left"_s, u"%1 pages exist, %2 apps are loaded"_s.arg(pages).arg(hub()->services().loadedIds().size()) }); }

    // At home the same things are there each time, and with the plain pages the same memory, give or take some hundred KB.
    if (!m_options.web && m_heaps.constLast() > m_heaps.constFirst() + HeapMayGrow)
    {
        findings.complaints.append({ u"more-memory"_s, u"%1 KB more than the first time at home"_s.arg((m_heaps.constLast() - m_heaps.constFirst()) / 1024) });
    }
}

/**
 * Home has one size, and all of it, the frame included, lies in the free part of the screen: what is below the taskbar cannot be pressed.
 * The program changes to its own frame or to the system's a moment after it has got its settings, and that makes the inside larger or
 * smaller. So the frame is measured when everything is at rest, and once more after every change.
 * `before`: where the window was beside the taskbar with another frame than now. Empty: it had this one, or was not.
 */
Task Run::fitIntoScreen(Findings& findings, QString before)
{
    for (int i = 0;; ++i)
    {
        co_await Pause { 400 };
        co_await untilRest(findings);
        MainWindow* const window = hub() && !m_life->isEnding() ? hub()->mainWindow() : nullptr;
        if (!window) { co_return; }
        const QRect free = window->screen()->availableGeometry();
        const QRect whole = window->frameGeometry();
        const QSize frame = whole.size() - window->size();
        if (i == 0 && !before.isEmpty())
        {
            // Up to here only the program has touched it.
            findings.notes.append(u"another frame: %1 before, %2 now"_s.arg(before, placeOf(whole)));
            findings.complaints += lookAtPlace(*hub(), u"By itself, with another frame and %1 before,"_s.arg(before));
        }
        const QSize wanted = HomeSize.boundedTo(free.size() - frame).expandedTo(window->minimumSize());
        if (window->size() == wanted && free.contains(whole)) { co_return; }
        if (i == FitTries)
        {
            findings.notes.append(u"home does not fit into the screen: %1, free are %2"_s.arg(placeOf(whole), placeOf(free)));
            // Where the smallest window has room it is the program that holds against it.
            const bool hasRoom = geometry::MainMinimum.boundedTo(free.size() - frame) == geometry::MainMinimum;
            if (hasRoom) { findings.complaints += lookAtPlace(*hub(), u"Told to be smaller and in the corner"_s); }
            co_return;
        }
        window->resize(wanted);
        if (!free.contains(QRect(whole.topLeft(), wanted + frame))) { window->move(free.topLeft()); }
    }
}

/**
 * The end: home, then the window's own close button, and "Quit" when the program asks. Where another program's window lies over the button the
 * window is told to close as by the taskbar. Whichever way it was: the program has to go. exec() writes it down.
 */
Task Run::quit()
{
    while (!hub() || m_life->isEnding()) { co_await Pause { 20 }; }
    if (m_options.script.isEmpty() || m_options.script.constLast().action != "home"_L1)
    {
        const Step home { .number = ++m_step, .action = u"home"_s };
        Findings findings;
        co_await play(home, findings);
        write(home, findings);
    }
    while (!hub() || m_life->isEnding()) { co_await Pause { 20 }; }
    m_trace.begin({ .number = ++m_step, .action = u"quit"_s }, m_clock.elapsed(), toJson(stateOf(hub(), *m_pages)));
    m_over = true;
    m_toldToQuit.start();
    while (!m_life->isEnding() && m_toldToQuit.elapsed() < QuitMs)
    {
        // Each turn tells it to the program. What lies over its buttons is another program's, so then it is told without the mouse.
        co_await fetchBack(m_atQuit);
        if (m_life->isEnding()) { break; }
        std::optional<Step> press;
        QPushButton* covered = nullptr;
        for (const QWidget* window : windowsOnScreen())
        {
            const auto* box = qobject_cast<const Box*>(window);
            if (!box || box->buttons().isEmpty()) { continue; }
            QPushButton* const button = box->buttons().constLast();
            press = pressOn(nameOf(button), m_player->input());
            if (press) { press->pause = 780; }
            else if (!under(button->mapToGlobal(button->rect().center())).isEmpty()) { covered = button; }
        }
        if (!press && !covered) { press = pressOn(u"main/title/Close"_s, m_player->input()); }
        const int arrived = m_presses->tally().arrived;
        const bool isPressed = press && press->event.isEmpty();
        if (isPressed)
        {
            const QString other = under(press->first.point);
            m_atQuit.notes.append(u"%1 at %2,%3"_s.arg(press->first.control).arg(press->first.point.x()).arg(press->first.point.y()) + (other.isEmpty() ? QString() : u" under "_s + other));
            co_await Pause { press->pause };
            m_player->play(Actions::beats(*press));
            while (m_player->isPlaying()) { co_await Pause { 5 }; }
        }
        else if (covered)
        {
            m_atQuit.notes.append(u"%1 by itself, it is covered"_s.arg(nameOf(covered)));
            covered->click();
        }
        else
        {
            m_atQuit.notes.append(u"close window"_s);
            m_world->happen(u"close window"_s, {}, 0);
        }
        for (int i = 0; i < 60 && !m_life->isEnding(); ++i) { co_await Pause { 20 }; }
        if (isPressed && m_presses->tally().arrived == arrived) { m_atQuit.notes.last() += u", did not arrive"_s; }
    }
    if (!m_life->isEnding())
    {
        m_atQuit.complaints.append({ u"no-quit"_s, u"It was told to quit and is still there after %1 ms (%2)"_s.arg(m_toldToQuit.elapsed()).arg(m_atQuit.notes.last(std::min(3, int(m_atQuit.notes.size()))).join(u", "_s)) });
        {
            const LoopWatch::OwnWork own(*m_watch);
            look(m_atQuit);                                 // Now: exec() writes it down when the windows have gone.
        }
        QCoreApplication::exit(0);
    }
}

// ------------------------------------------------------------------------------------------------------------ the trace

void Run::keep(Findings& findings, const QImage& evidence)
{
    if (evidence.isNull()) { return; }
    const QString name = u"%1-difference.png"_s.arg(m_step, 5, 10, '0'_L1);
    if (evidence.save(m_options.folder + u'/' + name)) { findings.notes.append(name); }
}

/** Which window of another program lies there and gets the press, for the trace. Empty: none, or nobody knows. */
QString Run::under(QPoint point) const
{
    const std::optional<ScreenWindow> other = point.isNull() ? std::nullopt : m_player->input().strangerAt(point);
    return other ? other->told() : QString();
}

/** Every window with its place, and a picture. The first time in a step counts: after that the driver puts things right again. */
void Run::look(Findings& findings)
{
    if (!findings.seen.isEmpty()) { return; }
    QJsonArray screen;
    for (const ScreenWindow& one : m_player->input().windows())
    {
        screen.append(one.told() + (one.isOurs ? u" (ours)"_s : QString()) + (one.isInFront ? u" (in front)"_s : QString())
            + (one.isAlwaysOnTop ? u" (always on top)"_s : QString()) + (one.owner.isEmpty() ? QString() : u" (belongs to \"%1\")"_s.arg(one.owner.simplified().left(60))));
    }
    const QString name = u"%1"_s.arg(m_step, 5, 10, '0'_L1);
    findings.seen = { { "state"_L1, toJson(stateOf(hub(), *m_pages)) }, { "picture"_L1, m_trace.picture(name, false) }, { "forLog"_L1, m_trace.pictureForLog(name) } };
    if (!screen.isEmpty()) { findings.seen.insert("screen"_L1, screen); }
}

void Run::write(const Step& step, Findings& findings)
{
    const LoopWatch::OwnWork own(*m_watch);
    const auto [longest, atWork] = m_watch->takeLongest();
    findings.complaints += m_presses->takeComplaints();
    if (m_options.blockedMs > 0 && longest > m_options.blockedMs) { findings.complaints.append({ u"blocked"_s, u"The program did not listen for %1 ms, %2 of them at work"_s.arg(longest).arg(atWork) + howBusy() }); }
    findings.complaints.removeIf([this](const Complaint& one)
    {
        const QString key = one.rule + one.text;
        if (m_known.contains(key)) { return true; }
        m_known.insert(key);
        return false;
    });

    const State state = stateOf(hub(), *m_pages);
    const Presses::Tally tally = m_presses->take();
    QJsonObject line { { "after"_L1, toJson(state) }, { "longestMs"_L1, longest } };
    if (tally.arrived + tally.clicks > 0)
    {
        QJsonObject presses { { "arrived"_L1, tally.arrived }, { "onButtons"_L1, tally.onButtons }, { "clicks"_L1, tally.clicks }, { "effect"_L1, tally.jobs }, { "same"_L1, tally.same } };
        QJsonObject leftOut;
        for (auto rule = tally.leftOut.cbegin(); rule != tally.leftOut.cend(); ++rule) { leftOut.insert(rule.key(), rule.value()); }
        if (!leftOut.isEmpty()) { presses.insert("leftOut"_L1, leftOut); }
        line.insert("presses"_L1, presses);
    }
    if (!findings.notes.isEmpty()) { line.insert("notes"_L1, QJsonArray::fromStringList(findings.notes)); }
    const bool isWrong = !findings.complaints.isEmpty();
    if (isWrong)
    {
        look(findings);
        line.insert("picture"_L1, findings.seen.value("picture"_L1));
        line.insert("seen"_L1, findings.seen);
        line.insert("complaints"_L1, toJson(findings.complaints));
    }
    else if (m_options.pictureEvery > 0 && m_step % m_options.pictureEvery == 0) { line.insert("picture"_L1, m_trace.picture(u"%1"_s.arg(m_step, 5, 10, '0'_L1), true)); }
    QStringList others;
    for (const ScreenWindow& one : m_player->input().windows()) { if (!one.isOurs) { others.append(one.told()); } }
    if (others != m_others)
    {
        line.insert("others"_L1, QJsonArray::fromStringList(others));
        m_others = others;
    }
    m_trace.end(line);
    m_complaints += int(findings.complaints.size());
    for (const Complaint& one : std::as_const(findings.complaints)) { std::printf("step %-5d %-18s %s: %s\n", m_step, qPrintable(one.rule), qPrintable(step.action), qPrintable(one.text)); }
    if (isWrong) { std::fflush(stdout); }
}

} // namespace stress
