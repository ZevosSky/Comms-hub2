/**
 * @file Actions.cpp
 * @brief See Actions.h.
 *
 * Actions: "click" (also double, triple, and with the other buttons), "spam", "turns", "slip" (press, away, release), "hold",
 * "wheel", "drag", "keys", "hold key", "type", "paste", "compose", "event", "chase" (press what the press before has set in
 * motion), "rest" (wait, then check everything) and "home" (find the way back, then count).
 */
#include "Actions.h"

#include "World.h"

#include <QApplication>
#include <QCursor>
#include <QGuiApplication>
#include <QKeySequence>
#include <QScreen>

#include <algorithm>
#include <array>
#include <utility>

using namespace Qt::StringLiterals;

namespace stress
{

namespace
{

constexpr int LongestSpamMs = 6000;
constexpr int RestEvery = 5;                                ///< Steps, about.
constexpr int HomeEvery = 40;
constexpr int FirstHome = 20;                              ///< What is counted there is the measure for all that follows.

const QStringList& shortcuts()
{
    static const QStringList all { u"Ctrl+Tab"_s, u"Ctrl+Shift+Tab"_s, u"Ctrl+PgDown"_s, u"Ctrl+PgUp"_s, u"Ctrl+1"_s, u"Ctrl+2"_s, u"Ctrl+3"_s, u"Ctrl+5"_s, u"Ctrl+9"_s, u"Ctrl++"_s, u"Ctrl+-"_s,
        u"Ctrl+0"_s, u"Ctrl+F"_s, u"Ctrl+F"_s, u"Ctrl+,"_s, u"Ctrl+,"_s, u"Ctrl+R"_s, u"Ctrl+Shift+R"_s, u"Ctrl+W"_s, u"Alt+Left"_s, u"Alt+Right"_s, u"Ctrl+Up"_s, u"Ctrl+Down"_s, u"F5"_s };
    return all;
}

const QStringList& plainKeys()
{
    static const QStringList all { u"Tab"_s, u"Tab"_s, u"Tab"_s, u"Shift+Tab"_s, u"Esc"_s, u"Esc"_s, u"Return"_s, u"Return"_s, u"Space"_s, u"Space"_s, u"Up"_s, u"Down"_s, u"Left"_s, u"Right"_s, u"Home"_s, u"End"_s,
        u"PgUp"_s, u"PgDown"_s, u"Menu"_s, u"Shift+F10"_s, u"Del"_s, u"Backspace"_s, u"A"_s, u"Z"_s, u"F3"_s };
    return all;
}

QPoint pointOn(const QRect& seen, QPoint within)
{
    return seen.topLeft() + QPoint((seen.width() - 1) * within.x() / 1000, (seen.height() - 1) * within.y() / 1000);
}

/** A row of beats with a clock that runs along. */
class Hand
{
public:
    void wait(int milliseconds) { m_at += milliseconds; }
    void move(QPoint to) { add(Beat::Kind::Move, to); }
    void press(int button) { add(Beat::Kind::Press, {}, button); }
    void release(int button) { add(Beat::Kind::Release, {}, button); }
    void click(int button, int hold)
    {
        press(button);
        wait(hold);
        release(button);
    }
    void wheel(int notches, bool sideways) { add(sideways ? Beat::Kind::WheelSideways : Beat::Kind::Wheel, {}, notches); }

    /** "Ctrl+Shift+Tab". The key itself stays down for `hold`, and says so again every 30 ms after half a second. */
    void key(const QString& name, int hold)
    {
        const QKeyCombination chord = QKeySequence::fromString(name, QKeySequence::PortableText)[0];
        QList<int> held;
        const auto modifier = [&](Qt::KeyboardModifier one, Qt::Key key) { if (chord.keyboardModifiers().testFlag(one)) { held.append(key); } };
        modifier(Qt::ControlModifier, Qt::Key_Control);
        modifier(Qt::AltModifier, Qt::Key_Alt);
        modifier(Qt::ShiftModifier, Qt::Key_Shift);
        for (const int one : std::as_const(held)) { add(Beat::Kind::KeyDown, {}, one); }
        add(Beat::Kind::KeyDown, {}, chord.key());
        int left = hold;
        for (int pause = 500; left >= pause; pause = 30)
        {
            wait(pause);
            left -= pause;
            add(Beat::Kind::KeyRepeat, {}, chord.key());
        }
        wait(left);
        add(Beat::Kind::KeyUp, {}, chord.key());
        for (const int one : std::as_const(held)) { add(Beat::Kind::KeyUp, {}, one); }
    }

    QList<Beat> take() { return std::exchange(m_beats, {}); }

private:
    void add(Beat::Kind kind, QPoint point = {}, int detail = 0) { m_beats.append({ m_at, kind, point, detail }); }

    int m_at = 0;
    QList<Beat> m_beats;
};

} // namespace

// --------------------------------------------------------------------------------------------------------- steps to beats

bool Actions::aim(Step& step)
{
    bool found = true;
    for (Target* target : { &step.first, &step.second })
    {
        if (!target->isNamed()) { continue; }
        const std::optional<Control> control = findControl(target->control);
        if (control) { target->point = pointOn(control->seen, target->within); }
        else if (target == &step.first) { found = false; }
    }
    // A way is remembered as it was drawn. When its beginning is somewhere else now, all of it is.
    if (!step.way.isEmpty() && step.first.isNamed())
    {
        const QPoint moved = step.first.point - step.way.constFirst();
        for (QPoint& point : step.way) { point += moved; }
    }
    return found;
}

QList<Beat> Actions::beats(const Step& step)
{
    Hand hand;
    const QString& action = step.action;
    const int hold = step.hold;
    if (action == "rest"_L1)
    {
        // Qt only notices with the next movement that something else lies under the pointer now.
        if (!step.first.point.isNull()) { hand.move(step.first.point); }
    }
    else if (action == "click"_L1 || action == "spam"_L1 || action == "hold"_L1)
    {
        hand.move(step.first.point);
        for (int i = 0; i < step.count; ++i)
        {
            hand.click(step.button, hold);
            hand.wait(std::max(0, step.every - hold));
        }
    }
    else if (action == "turns"_L1 || action == "chase"_L1)
    {
        for (int i = 0; i < step.count; ++i)
        {
            hand.move(i % 2 == 0 ? step.first.point : step.second.point);
            hand.click(step.button, hold);
            hand.wait(std::max(0, step.every - hold));
        }
    }
    else if (action == "slip"_L1)
    {
        hand.move(step.first.point);
        hand.press(step.button);
        hand.wait(hold);
        for (int i = 1; i <= 4; ++i)
        {
            hand.move(step.first.point + (step.second.point - step.first.point) * i / 4);
            hand.wait(8);
        }
        hand.release(step.button);
    }
    else if (action == "wheel"_L1)
    {
        hand.move(step.first.point);
        for (int i = 0; i < step.count; ++i)
        {
            hand.wheel(step.value < 0 ? -1 : 1, step.button == 2);
            hand.wait(step.every);
        }
    }
    else if (action == "drag"_L1 && !step.way.isEmpty())
    {
        hand.move(step.way.constFirst());
        hand.press(step.button);
        hand.wait(hold);
        for (const QPoint& point : step.way)
        {
            hand.move(point);
            hand.wait(step.every);
        }
        hand.release(step.button);
    }
    else if (action == "keys"_L1 || action == "hold key"_L1)
    {
        for (int i = 0; i < step.count; ++i)
        {
            for (const QString& key : step.keys)
            {
                hand.key(key, hold);
                hand.wait(step.every);
            }
        }
    }
    else if (action == "type"_L1)
    {
        hand.move(step.first.point);
        hand.click(1, 20);
        hand.wait(60);
        for (const QChar& letter : step.text)
        {
            hand.key(letter == u' ' ? u"Space"_s : QString(letter), 3);
            hand.wait(step.every);
        }
    }
    else if (action == "paste"_L1 || action == "compose"_L1)
    {
        hand.move(step.first.point);
        hand.click(1, 20);
        hand.wait(60);
        if (step.count > 1) { hand.key(u"Ctrl+A"_s, 5); }   // In place of what is there.
        // What is composed comes from the driver itself once the field has the keyboard.
        if (action == "paste"_L1) { hand.key(u"Ctrl+V"_s, 10); }
    }
    return hand.take();
}

// ---------------------------------------------------------------------------------------------------------- new steps

std::optional<Control> Actions::pick(const QList<Control>& from, std::initializer_list<ControlKind> kinds)
{
    QList<const Control*> fit;
    for (const Control& control : from) { if (std::ranges::find(kinds, control.kind) != kinds.end()) { fit.append(&control); } }
    // The pages of the test have more buttons than the program shows. Its own come first.
    const auto isOwn = [](const Control* one) { return !isOfPage(one->name); };
    if (std::ranges::any_of(fit, isOwn) && m_dice.chance(80)) { fit.removeIf([&](const Control* one) { return !isOwn(one); }); }
    if (fit.isEmpty()) { return std::nullopt; }
    // Of three the one that had the fewest turns, so that everything gets one. "Quit" and the like also have theirs, only not so
    // often: afterwards everything begins anew.
    const Control* chosen = nullptr;
    for (int i = 0; i < 3; ++i)
    {
        const Control* const one = m_dice.oneOf(fit);
        if (endsTheProgram(one->name) && !m_dice.chance(8)) { continue; }
        if (!chosen || m_turns.value(one->name) < m_turns.value(chosen->name)) { chosen = one; }
    }
    if (!chosen) { chosen = m_dice.oneOf(fit); }
    ++m_turns[chosen->name];
    return *chosen;
}

Target Actions::onControl(const Control& control)
{
    // Mostly well on it, sometimes at its very edge.
    const auto place = [this] { return m_dice.chance(85) ? m_dice.in(150, 850) : m_dice.oneOf(std::array { 0, 1000 }); };
    Target target { .control = control.name, .within = { place(), place() } };
    target.point = pointOn(control.seen, target.within);
    return target;
}

Target Actions::somewhere()
{
    const QScreen* screen = QGuiApplication::primaryScreen();
    const QList<QWidget*> windows = windowsOnScreen();
    QRect area = screen ? screen->availableGeometry() : QRect(0, 0, 800, 600); // A press on the taskbar starts other programs.
    // The file dialog belongs to Qt and could change files.
    if (!windows.isEmpty() && m_dice.chance(85))
    {
        const QWidget* const window = m_dice.oneOf(windows);
        const QRect all = inReach(*window, { window->mapToGlobal(QPoint(0, 0)), window->size() });
        if (windowKind(window) != "file dialog"_L1 && !all.isEmpty()) { area = all; }
    }
    return { .point = { m_dice.in(area.left(), area.right()), m_dice.in(area.top(), area.bottom()) } };
}

Target Actions::anyTarget()
{
    const std::optional<Control> control = m_dice.chance(80) ? pick(controlsOnScreen(), { ControlKind::Button, ControlKind::Button, ControlKind::Field, ControlKind::Menu, ControlKind::Scroll, ControlKind::Page }) : std::nullopt;
    return control ? onControl(*control) : somewhere();
}

QString Actions::oddText()
{
    switch (m_dice.in(0, 9))
    {
    case 0: return QString(m_dice.in(2000, 40000), u'W');
    case 1: return u"\u202Egnp.exe \u05E9\u05DC\u05D5\u05DD \u0645\u0631\u062D\u0628\u0627 abc"_s;
    case 2: return u"\U0001F468\u200D\U0001F469\u200D\U0001F467\u200D\U0001F466\U0001F1E9\U0001F1EA e\u0301\u0301\u0301\u0301"_s.repeated(m_dice.in(1, 30));
    case 3: return u"a\0b\x01\x02\x1b[31m\x7f\r\n\t\u2028\u2029\uFEFF\u200B"_s;
    case 4: return u"<b>bold</b> &amp; <img src=x> %1 %n %s \\n"_s;
    case 5: return u"https://user:pass@xn--e1afmkfd.example.com:8443/%2e%2e/\u043F?q=\"'#frag"_s;
    case 6: return u"javascript:alert(1)"_s;
    case 7: return QString(QChar(0xD800)) + u"x"_s + QChar(0xDFFF);     // Halves of characters.
    case 8: return u"   \t  "_s;
    default: return u"word "_s.repeated(m_dice.in(1, 60));
    }
}

void Actions::drawDrag(Step& step, const QList<Control>& controls)
{
    QRect area = QGuiApplication::primaryScreen() ? QGuiApplication::primaryScreen()->geometry() : QRect(0, 0, 800, 600);
    const std::optional<Control> control = pick(controls, { ControlKind::Button, ControlKind::Scroll });
    const std::optional<Control> ground = pick(controls, { ControlKind::Ground });
    if (ground && m_dice.chance(45))
    {
        // The title row, an edge or a corner of the window.
        const int where = m_dice.in(0, 3);
        const int across = m_dice.in(0, 1000), down = m_dice.in(0, 1000);
        step.first = onControl(*ground);
        step.first.within = where == 0 ? QPoint(across, 18) : where == 1 ? QPoint(across < 500 ? 1 : 999, down) : where == 2 ? QPoint(across, down < 500 ? 1 : 999) : QPoint(across < 500 ? 1 : 999, down < 500 ? 1 : 999);
        step.first.point = pointOn(ground->seen, step.first.within);
    }
    else { step.first = control ? onControl(*control) : somewhere(); }
    QPoint at = step.first.point;
    const QPoint direction(m_dice.in(-25, 25), m_dice.in(-25, 25));
    const int points = m_dice.in(3, 40);
    for (int i = 0; i < points; ++i)
    {
        step.way.append(at);
        at += direction + QPoint(m_dice.in(-6, 6), m_dice.in(-6, 6));
        at = { std::clamp(at.x(), area.left(), area.right()), std::clamp(at.y(), area.top(), area.bottom()) };
    }
    if (m_dice.chance(20)) { step.way.append(step.first.point); }   // Back to where it began.
}

void Actions::drawKeys(Step& step)
{
    const int count = m_dice.in(1, 25);
    for (int i = 0; i < count; ++i) { step.keys.append(m_dice.oneOf(m_dice.chance(55) ? plainKeys() : shortcuts())); }
    step.every = m_dice.in(0, 90);
    step.hold = m_dice.in(0, 25);
}

Step Actions::draw(int number)
{
    Step step { .number = number };
    step.pause = m_dice.weighed<int>({ { 5, 0 }, { 6, m_dice.in(5, 80) }, { 4, m_dice.in(80, 400) } });
    if (number % HomeEvery == FirstHome) { step.action = u"home"_s; return step; }
    if (m_dice.in(1, RestEvery) == 1)
    {
        step.action = u"rest"_s;
        step.first.point = QCursor::pos() + QPoint(QCursor::pos().x() % 2 ? -1 : 1, 0);
        return step;
    }

    const QWidget* const modal = QApplication::activeModalWidget();
    if (modal && windowKind(modal) == "file dialog"_L1)
    {
        step.action = u"keys"_s;                            // It is Qt's, so it is only closed again.
        step.keys = { u"Esc"_s };
        step.pause += 200;
        return step;
    }

    const QList<Control> controls = controlsOnScreen();
    if (controls.isEmpty() && m_dice.chance(60))
    {
        // Nothing is in sight any more, so somebody fetches it back.
        step.action = u"event"_s;
        step.event = m_dice.oneOf(QStringList { u"reveal"_s, u"second start"_s, u"tray open"_s, u"tray dock"_s });
        return step;
    }
    const std::initializer_list<ControlKind> pressable { ControlKind::Button, ControlKind::Menu, ControlKind::Field };
    // It is there for ten seconds of a whole run, so it does not wait for its turn.
    const auto restart = std::ranges::find_if(controls, [](const Control& one) { return one.name.endsWith("/Restart now"_L1); });
    const std::optional<Control> control = restart != controls.end() && m_dice.chance(80) ? std::optional(*restart) : pick(controls, pressable);
    step.action = m_dice.weighed<QString>({ { 26, u"click"_s }, { 9, u"spam"_s }, { 7, u"turns"_s }, { 6, u"chase"_s }, { 5, u"slip"_s }, { 3, u"hold"_s }, { 7, u"wheel"_s }, { 9, u"drag"_s },
        { 10, u"keys"_s }, { 3, u"hold key"_s }, { 6, u"type"_s }, { 3, u"paste"_s }, { 2, u"compose"_s }, { 14, u"event"_s } });
    step.first = control && m_dice.chance(80) ? onControl(*control) : somewhere();
    step.hold = m_dice.in(0, 30);
    if (step.action == "click"_L1)
    {
        step.count = m_dice.weighed<int>({ { 7, 1 }, { 3, 2 }, { 1, 3 } });
        step.every = m_dice.in(20, 180);
        step.button = m_dice.weighed<int>({ { 8, 1 }, { 2, 3 }, { 1, 2 } });
    }
    else if (step.action == "spam"_L1)
    {
        step.every = m_dice.in(5, 80);
        step.count = std::min(m_dice.in(20, 500), LongestSpamMs / step.every);
        step.hold = std::min(step.hold, step.every / 2);
    }
    else if (step.action == "turns"_L1)
    {
        const std::optional<Control> other = pick(controls, pressable);
        step.second = other ? onControl(*other) : somewhere();
        step.count = m_dice.in(4, 60);
        step.every = m_dice.in(5, 90);
        step.hold = std::min(step.hold, step.every / 2);
    }
    else if (step.action == "chase"_L1)
    {
        // What slides or fades, and then something in it or beside it before it has arrived.
        QList<Control> movers = controls;
        movers.removeIf([](const Control& one) { return !(one.name.endsWith("/Settings"_L1) || one.name.contains("Find"_L1) || one.name.contains("find"_L1) || one.name.contains("Dock"_L1) || one.name.contains("dock"_L1)
                                                         || one.name.contains("theme"_L1) || one.name.contains("Collapse"_L1) || one.name.contains("Add"_L1) || one.name.contains("Sleep"_L1) || one.name.contains("Hide"_L1) || one.name.contains("Maximise"_L1)); });
        if (const std::optional<Control> mover = pick(movers, pressable)) { step.first = onControl(*mover); }
        const std::optional<Control> other = pick(controls, pressable);
        step.second = other ? onControl(*other) : somewhere();
        step.count = m_dice.in(2, 4);
        step.every = m_dice.in(1, 260);
        step.hold = std::min(step.hold, step.every / 2);
    }
    else if (step.action == "slip"_L1) { step.second = anyTarget(); }
    else if (step.action == "hold"_L1) { step.hold = m_dice.in(500, 1800); }
    else if (step.action == "wheel"_L1)
    {
        // On the ground of a desktop the wheel may go to another one, and the program with its windows is gone.
        if (const Target other = anyTarget(); QApplication::topLevelAt(other.point)) { step.first = other; }
        else if (control) { step.first = onControl(*control); }
        else
        {
            step.action = u"rest"_s;
            step.first = {};
            return step;
        }
        step.count = m_dice.in(1, 40);
        step.every = m_dice.in(0, 40);
        step.value = m_dice.chance(50) ? 1 : -1;
        step.button = m_dice.chance(85) ? 1 : 2;
    }
    else if (step.action == "drag"_L1)
    {
        step.every = m_dice.in(4, 25);
        drawDrag(step, controls);
    }
    else if (step.action == "keys"_L1) { drawKeys(step); }
    else if (step.action == "hold key"_L1)
    {
        step.keys = { m_dice.oneOf(m_dice.chance(60) ? plainKeys() : shortcuts()) };
        step.hold = m_dice.in(550, 2000);
    }
    else if (step.action == "type"_L1 || step.action == "paste"_L1 || step.action == "compose"_L1)
    {
        if (const std::optional<Control> field = pick(controls, { ControlKind::Field })) { step.first = onControl(*field); }
        else if (const std::optional<Control> page = pick(controls, { ControlKind::Page })) { step.first = onControl(*page); }
        step.count = m_dice.in(1, 2);
        step.every = m_dice.in(0, 60);
        // Long enough that something can come between two letters.
        if (step.action == "type"_L1) { step.every = m_dice.in(15, 90); }
        step.text = step.action == "type"_L1 ? m_dice.oneOf(QStringList { u"some words and then some more"_s, u"mail.example.com/inbox"_s, u"gmail"_s, u"p3"_s, u"xyzzy 12345 xyzzy 12345"_s }) : oddText();
    }
    if (step.action == "event"_L1) { step.first = {}; }

    // Something may happen just then.
    if (step.action == "event"_L1 || m_dice.chance(22))
    {
        const int direction = step.value;
        m_world.draw(m_dice, step);
        if (step.action == "wheel"_L1) { step.event.clear(); step.app.clear(); step.value = direction; }
        else { step.after = step.action == "event"_L1 ? 0 : m_dice.in(0, 400); }
    }
    return step;
}

} // namespace stress
