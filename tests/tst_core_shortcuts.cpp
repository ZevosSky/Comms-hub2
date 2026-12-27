/**
 * @file tst_core_shortcuts.cpp
 * @brief The keyboard map.
 */
#include "core/Shortcuts.h"

#include <QTest>

using namespace hub;
using Action = Shortcut::Action;

namespace
{

constexpr int Page = -1; ///< The page keeps the key.

const Qt::KeyboardModifiers None = Qt::NoModifier;
const Qt::KeyboardModifiers Ctrl = Qt::ControlModifier;
const Qt::KeyboardModifiers Shift = Qt::ShiftModifier;
const Qt::KeyboardModifiers Alt = Qt::AltModifier;
const Qt::KeyboardModifiers Meta = Qt::MetaModifier;
const Qt::KeyboardModifiers Keypad = Qt::KeypadModifier;
const Qt::KeyboardModifiers Group = Qt::GroupSwitchModifier;

} // namespace

class CoreShortcutsTest : public QObject
{
    Q_OBJECT

private slots:
    void init() { QTest::failOnWarning(); }
    void press_data();
    void press();
    void digits();
    void modifiersThatType();
    void heldKeys_data();
    void heldKeys();
};

void CoreShortcutsTest::press_data()
{
    QTest::addColumn<int>("key");
    QTest::addColumn<Qt::KeyboardModifiers>("modifiers");
    QTest::addColumn<int>("action");
    QTest::addColumn<int>("value");

    const auto row = [](const char* name, int key, Qt::KeyboardModifiers modifiers, Action action, int value = 0)
    {
        QTest::newRow(name) << key << modifiers << int(action) << value;
    };
    row("Ctrl+Tab", Qt::Key_Tab, Ctrl, Action::Cycle, 1);
    row("Ctrl+Shift+Tab as Qt sends it", Qt::Key_Backtab, Ctrl | Shift, Action::Cycle, -1);
    row("Ctrl+Shift+Tab", Qt::Key_Tab, Ctrl | Shift, Action::Cycle, -1);
    row("Ctrl+PageDown", Qt::Key_PageDown, Ctrl, Action::Cycle, 1);
    row("Ctrl+PageUp", Qt::Key_PageUp, Ctrl, Action::Cycle, -1);
    row("Ctrl+PageUp on the numpad", Qt::Key_PageUp, Ctrl | Keypad, Action::Cycle, -1);
    row("Ctrl+R", Qt::Key_R, Ctrl, Action::Reload);
    row("Ctrl+Shift+R", Qt::Key_R, Ctrl | Shift, Action::HardReload);
    row("Ctrl+R on a Russian keyboard", 0x041A, Ctrl, Action::Reload);
    row("F5", Qt::Key_F5, None, Action::Reload);
    row("Shift+F5", Qt::Key_F5, Shift, Action::HardReload);
    row("Ctrl+F5", Qt::Key_F5, Ctrl, Action::HardReload);
    row("Ctrl+Shift+F5", Qt::Key_F5, Ctrl | Shift, Action::HardReload);
    row("Ctrl+=", Qt::Key_Equal, Ctrl, Action::ZoomIn);
    row("Ctrl+Shift+=", Qt::Key_Plus, Ctrl | Shift, Action::ZoomIn);
    row("Ctrl+numpad +", Qt::Key_Plus, Ctrl | Keypad, Action::ZoomIn);
    row("Ctrl+-", Qt::Key_Minus, Ctrl, Action::ZoomOut);
    row("Ctrl+Shift+-", Qt::Key_Underscore, Ctrl | Shift, Action::ZoomOut);
    row("Ctrl+numpad -", Qt::Key_Minus, Ctrl | Keypad, Action::ZoomOut);
    row("Ctrl+0", Qt::Key_0, Ctrl, Action::ZoomReset);
    row("Ctrl+numpad 0", Qt::Key_0, Ctrl | Keypad, Action::ZoomReset);
    row("Ctrl+F", Qt::Key_F, Ctrl, Action::Find);
    row("Ctrl+F on a Russian keyboard", 0x0410, Ctrl, Action::Find);
    row("Alt+Left", Qt::Key_Left, Alt, Action::Back);
    row("Alt+Right", Qt::Key_Right, Alt, Action::Forward);
    row("Alt+Left on the numpad", Qt::Key_Left, Alt | Keypad, Action::Back);
    row("Back key", Qt::Key_Back, None, Action::Back);
    row("Forward key", Qt::Key_Forward, None, Action::Forward);
    row("Ctrl+Shift+I", Qt::Key_I, Ctrl | Shift, Action::DevTools);
    row("F12", Qt::Key_F12, None, Action::DevTools);
    row("Ctrl+,", Qt::Key_Comma, Ctrl, Action::ToggleSettings);
    row("Ctrl+W", Qt::Key_W, Ctrl, Action::Swallow);
    row("Ctrl+Shift+W", Qt::Key_W, Ctrl | Shift, Action::Swallow);
    row("Ctrl+W on a Russian keyboard", 0x0426, Ctrl, Action::Swallow);

    const auto page = [](const char* name, int key, Qt::KeyboardModifiers modifiers)
    {
        QTest::newRow(name) << key << modifiers << Page << 0;
    };
    page("1", Qt::Key_1, None);
    page("numpad 1", Qt::Key_1, Keypad);
    page("Ctrl+End on the numpad", Qt::Key_End, Ctrl | Keypad);
    page("Ctrl+Q", Qt::Key_Q, Ctrl);
    page("Ctrl+C", Qt::Key_C, Ctrl);
    page("Ctrl+V", Qt::Key_V, Ctrl);
    page("Ctrl+I", Qt::Key_I, Ctrl);
    page("Ctrl+K", Qt::Key_K, Ctrl);
    page("Ctrl+Shift+F", Qt::Key_F, Ctrl | Shift);
    page("Ctrl+Shift+,", Qt::Key_Comma, Ctrl | Shift);
    page("Ctrl+Shift+0", Qt::Key_0, Ctrl | Shift);
    page("Ctrl+Shift+PageDown", Qt::Key_PageDown, Ctrl | Shift);
    page("Ctrl+'", Qt::Key_Apostrophe, Ctrl);
    page("Ctrl+&", Qt::Key_Ampersand, Ctrl | Shift);
    page("R", Qt::Key_R, None);
    page("Shift+R", Qt::Key_R, Shift);
    page("W", Qt::Key_W, None);
    page("Left", Qt::Key_Left, None);
    page("Ctrl+Left", Qt::Key_Left, Ctrl);
    page("Alt+Shift+Left", Qt::Key_Left, Alt | Shift);
    page("Ctrl+Alt+Left", Qt::Key_Left, Ctrl | Alt);
    page("Meta+Left", Qt::Key_Left, Meta);
    page("Alt+Up", Qt::Key_Up, Alt);
    page("Tab", Qt::Key_Tab, None);
    page("Shift+Tab", Qt::Key_Backtab, Shift);
    page("Alt+Tab", Qt::Key_Tab, Alt);
    page("Ctrl+F12", Qt::Key_F12, Ctrl);
    page("Shift+F12", Qt::Key_F12, Shift);
    page("Alt+F5", Qt::Key_F5, Alt);
    page("Meta+F5", Qt::Key_F5, Meta);
    page("Alt+F4", Qt::Key_F4, Alt);
    page("Ctrl alone", Qt::Key_Control, Ctrl);
    page("unknown", Qt::Key_unknown, Ctrl);
    page("nothing", 0, Ctrl);
}

void CoreShortcutsTest::press()
{
    QFETCH(int, key);
    QFETCH(Qt::KeyboardModifiers, modifiers);
    QFETCH(int, action);
    QFETCH(int, value);
    const std::optional<Shortcut> result = resolveShortcut(key, modifiers, false);
    QCOMPARE(result ? int(result->action) : Page, action);
    QCOMPARE(result ? result->value : 0, value);
}

void CoreShortcutsTest::digits()
{
    for (int digit = 1; digit <= 9; ++digit)
    {
        for (const Qt::KeyboardModifiers modifiers : { Ctrl, Ctrl | Keypad, Ctrl | Shift }) // French digits need Shift.
        {
            const std::optional<Shortcut> result = resolveShortcut(Qt::Key_0 + digit, modifiers, false);
            QVERIFY(result);
            QCOMPARE(int(result->action), int(Action::SelectIndex));
            QCOMPARE(result->value, digit - 1);
        }
    }
    // The same keys on a French keyboard, without Shift.
    const QList<QPair<int, int>> french { { Qt::Key_Ampersand, 1 }, { Qt::Key_Eacute, 2 }, { Qt::Key_QuoteDbl, 3 },
        { Qt::Key_ParenLeft, 5 }, { Qt::Key_Egrave, 7 }, { Qt::Key_Ccedilla, 9 } };
    for (const auto& [key, digit] : french)
    {
        const std::optional<Shortcut> result = resolveShortcut(key, Ctrl, false);
        QVERIFY(result);
        QCOMPARE(int(result->action), int(Action::SelectIndex));
        QCOMPARE(result->value, digit - 1);
    }
    const std::optional<Shortcut> zero = resolveShortcut(Qt::Key_Agrave, Ctrl, false);
    QVERIFY(zero);
    QCOMPARE(int(zero->action), int(Action::ZoomReset));
}

void CoreShortcutsTest::modifiersThatType()
{
    // AltGr types characters: Ctrl+Alt on Windows, a group switch in Qt. No Ctrl shortcut may take those.
    const QList<int> keys { Qt::Key_0, Qt::Key_1, Qt::Key_9, Qt::Key_R, Qt::Key_F, Qt::Key_I, Qt::Key_W, Qt::Key_Comma, Qt::Key_Plus,
        Qt::Key_Minus, Qt::Key_Equal, Qt::Key_Tab, Qt::Key_Backtab, Qt::Key_PageUp, Qt::Key_PageDown, Qt::Key_F5, Qt::Key_F12 };
    for (const int key : keys)
    {
        for (const Qt::KeyboardModifiers modifiers : { Ctrl | Alt, Ctrl | Alt | Shift, Ctrl | Group, Ctrl | Alt | Group, Group, Ctrl | Meta })
        {
            QVERIFY2(!resolveShortcut(key, modifiers, false), qPrintable(QString::number(key, 16)));
        }
    }
}

void CoreShortcutsTest::heldKeys_data()
{
    QTest::addColumn<int>("key");
    QTest::addColumn<Qt::KeyboardModifiers>("modifiers");
    QTest::addColumn<bool>("repeats");

    QTest::newRow("reload") << int(Qt::Key_R) << Ctrl << false;
    QTest::newRow("F5") << int(Qt::Key_F5) << None << false;
    QTest::newRow("developer tools") << int(Qt::Key_F12) << None << false;
    QTest::newRow("app number") << int(Qt::Key_1) << Ctrl << false;
    QTest::newRow("find") << int(Qt::Key_F) << Ctrl << false;
    QTest::newRow("settings") << int(Qt::Key_Comma) << Ctrl << false;
    QTest::newRow("zoom in") << int(Qt::Key_Equal) << Ctrl << true;
    QTest::newRow("zoom out") << int(Qt::Key_Minus) << Ctrl << true;
    QTest::newRow("switch") << int(Qt::Key_Tab) << Ctrl << true;
    QTest::newRow("back") << int(Qt::Key_Left) << Alt << true;
    QTest::newRow("forward") << int(Qt::Key_Right) << Alt << true;
    QTest::newRow("Ctrl+W never gets through") << int(Qt::Key_W) << Ctrl << true;
}

void CoreShortcutsTest::heldKeys()
{
    QFETCH(int, key);
    QFETCH(Qt::KeyboardModifiers, modifiers);
    QFETCH(bool, repeats);
    QVERIFY(resolveShortcut(key, modifiers, false));
    QCOMPARE(resolveShortcut(key, modifiers, true).has_value(), repeats);
}

QTEST_GUILESS_MAIN(CoreShortcutsTest)
#include "tst_core_shortcuts.moc"
