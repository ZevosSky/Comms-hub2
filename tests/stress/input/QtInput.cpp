/**
 * @file QtInput.cpp
 * @brief Events put straight into Qt's queue, as its own platform plug-in would. No grab of the system, no window manager and
 *        no other program take part, so what is found with this has to be seen once more with real events.
 *
 * On the "offscreen" platform Qt itself says where the pointer is, and which window it enters and leaves, but only when the
 * pointer moves. A window system also says so when it is the window that has moved, and while a button is held it says nothing of
 * the kind: the window that was pressed has the pointer until the button is released.
 */
#include "input/Input.h"

#include <QApplication>
#include <QCursor>
#include <QElapsedTimer>
#include <QMouseEvent>
#include <QPointer>
#include <QTest>
#include <QTimer>
#include <QWidget>
#include <QWindow>

#include <algorithm>
#include <functional>
#include <utility>

using namespace Qt::StringLiterals;

namespace stress
{

namespace
{

Qt::MouseButton buttonOf(int number) { return number == 3 ? Qt::RightButton : number == 2 ? Qt::MiddleButton : Qt::LeftButton; }

QString textOf(int qtKey, Qt::KeyboardModifiers held)
{
    if (held.testAnyFlags(Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) { return {}; }
    if (qtKey >= Qt::Key_A && qtKey <= Qt::Key_Z)
    {
        const QChar letter(qtKey);
        return held.testFlag(Qt::ShiftModifier) ? letter : letter.toLower();
    }
    if (qtKey >= 0x20 && qtKey <= 0xff) { return QChar(qtKey); }
    switch (qtKey)
    {
    case Qt::Key_Return:
    case Qt::Key_Enter: return u"\r"_s;
    case Qt::Key_Tab: return u"\t"_s;
    case Qt::Key_Escape: return QChar(0x1b);
    case Qt::Key_Backspace: return u"\b"_s;
    case Qt::Key_Delete: return QChar(0x7f);
    default: return {};
    }
}

/** Lives in the thread of the windows; the player's calls arrive there one after the other. */
class Desk : public QObject
{
public:
    Desk()
    {
        m_clock.start();
        if (QGuiApplication::platformName() == "offscreen"_L1) { qGuiApp->installEventFilter(this); }
    }

    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (!watched->isWindowType()) { return false; }
        if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonRelease || event->type() == QEvent::MouseMove)
        {
            // By what arrives, in its order. A release may have been lost with its window; then the next movement says so.
            const bool holds = static_cast<QMouseEvent*>(event)->buttons() != Qt::NoButton;
            if (holds) { m_holds = true; }
            else if (m_holds) { QMetaObject::invokeMethod(this, &Desk::letGo, Qt::QueuedConnection); }
        }
        if (m_holds && (event->type() == QEvent::Enter || event->type() == QEvent::Leave)) { return m_hasMissed = true; }
        if (event->type() == QEvent::MouseMove && !m_agrees && static_cast<QMouseEvent*>(event)->source() == Qt::MouseEventSynthesizedByQt)
        {
            m_agrees = true;                                // The first one that Qt has made of a new place of the pointer.
            m_ahead = int(static_cast<QMouseEvent*>(event)->timestamp()) - m_firstMove;
        }
        const bool hasMoved = event->type() == QEvent::Move || event->type() == QEvent::Resize;
        if (hasMoved && !std::exchange(m_looksAgain, true)) { QMetaObject::invokeMethod(this, &Desk::lookAgain, Qt::QueuedConnection); }
        return false;
    }

    /** One movement of the hand. While a window is becoming the active one, the rest of the hand waits. */
    void take(std::function<void()> work)
    {
        m_coming.append(std::move(work));
        while (!m_waits && !m_coming.isEmpty()) { m_coming.takeFirst()(); }
    }

    int now() const { return int(m_clock.elapsed()) + 1; }
    void setTime(int time) { m_time = time; }

    void move(QPoint to)
    {
        m_at = to;
        lookAgain();                                        // Qt says nothing when one window lies on another, or waits for a dialog.
        if (m_firstMove == 0) { m_firstMove = now(); }
        QCursor::setPos(to);
        // While a button is down, the window that was pressed gets every move, as if it held the pointer.
        if (QWindow* window = m_pressed ? m_pressed.data() : windowAt()) { mouse(*window, Qt::NoButton, QEvent::MouseMove); }
    }

    void button(int number, bool down)
    {
        const Qt::MouseButton one = buttonOf(number);
        QWindow* window = m_pressed ? m_pressed.data() : windowAt();
        m_buttons.setFlag(one, down);
        if (down && window && !m_pressed)
        {
            m_pressed = window;
            // A click brings a window to the front, unless a dialog stands before it.
            const QWindow* const modal = QGuiApplication::modalWindow();
            const bool takesKeys = !(window->flags() & Qt::WindowDoesNotAcceptFocus) && window->type() != Qt::Popup && window->type() != Qt::ToolTip;
            if (takesKeys && QGuiApplication::focusWindow() != window && (!modal || modal == window))
            {
                // On a desktop it is the active one before it gets the press.
                window->requestActivate();
                m_waits = true;
                QTimer::singleShot(2, this, [this, one]
                {
                    m_waits = false;
                    if (m_pressed) { mouse(*m_pressed, one, QEvent::MouseButtonPress); }
                    while (!m_waits && !m_coming.isEmpty()) { m_coming.takeFirst()(); }
                });
                return;
            }
        }
        if (window) { mouse(*window, one, down ? QEvent::MouseButtonPress : QEvent::MouseButtonRelease); }
        if (m_buttons == Qt::NoButton) { m_pressed = nullptr; }
    }

    void wheel(int notches, bool sideways)
    {
        QWindow* window = windowAt();
        if (!window) { return; }
        const QPoint turn = sideways ? QPoint(notches * 120, 0) : QPoint(0, notches * 120);
        qt_handleWheelEvent(window, window->mapFromGlobal(QPointF(m_at)), m_at, {}, turn, m_held, Qt::NoScrollPhase);
    }

    void key(int qtKey, bool down, bool repeat)
    {
        const Qt::KeyboardModifier modifier = qtKey == Qt::Key_Shift ? Qt::ShiftModifier : qtKey == Qt::Key_Control ? Qt::ControlModifier
            : qtKey == Qt::Key_Alt ? Qt::AltModifier : qtKey == Qt::Key_Meta ? Qt::MetaModifier : Qt::NoModifier;
        if (modifier == Qt::NoModifier || !down) { m_held.setFlag(modifier, false); }
        const int named = qtKey == Qt::Key_Tab && m_held.testFlag(Qt::ShiftModifier) ? int(Qt::Key_Backtab) : qtKey;
        if (QWindow* window = keysWindow())
        {
            qt_handleKeyEvent(window, down ? QEvent::KeyPress : QEvent::KeyRelease, named, m_held, textOf(qtKey, m_held), repeat);
        }
        if (modifier != Qt::NoModifier && down) { m_held.setFlag(modifier, true); }
    }

private:
    void letGo()
    {
        if (m_buttons != Qt::NoButton) { return; }          // Pressed again meanwhile.
        m_holds = false;
        if (!std::exchange(m_hasMissed, false)) { return; }
        lookAgain();
        QWindow* const window = windowAt();
        const auto all = QApplication::topLevelWidgets();
        if (!window || std::ranges::any_of(all, [window](const QWidget* one) { return one->windowHandle() == window && one->underMouse(); })) { return; }
        const QPointF place = window->mapFromGlobal(QPointF(m_at));
        QEnterEvent enter(place, place, m_at);
        QCoreApplication::sendEvent(window, &enter);
    }

    void lookAgain()
    {
        m_looksAgain = false;
        if (m_buttons != Qt::NoButton) { return; }
        for (const QWidget* const widget : QApplication::topLevelWidgets())
        {
            if (!widget->windowHandle() || widget->geometry().contains(m_at)) { continue; }
            const auto parts = widget->findChildren<QWidget*>();
            if (!widget->underMouse() && std::ranges::none_of(parts, &QWidget::underMouse)) { continue; }
            QEvent leave(QEvent::Leave);
            QCoreApplication::sendEvent(widget->windowHandle(), &leave);
        }
    }

    /** A dialog stands before the window it belongs to, which "offscreen" does not know. A menu stands before both. */
    QWindow* windowAt() const
    {
        QWindow* const found = QGuiApplication::topLevelAt(m_at);
        QWindow* const modal = QGuiApplication::modalWindow();
        const bool isMenu = found && found->type() == Qt::Popup;
        return !isMenu && modal && modal->isVisible() && modal->geometry().contains(m_at) ? modal : found;
    }

    /** When the active window has gone, a desktop gives the keyboard to another one; when a dialog stands before it, to the dialog. */
    static QWindow* keysWindow()
    {
        QWindow* next = QGuiApplication::modalWindow();
        QWindow* const active = QGuiApplication::focusWindow();
        if (active && (!next || !next->isVisible() || active == next || active->type() == Qt::Popup)) { return active; }
        for (QWindow* const window : QGuiApplication::topLevelWindows())
        {
            if (!next && window->isExposed() && !(window->flags() & Qt::WindowDoesNotAcceptFocus) && window->type() != Qt::ToolTip) { next = window; }
        }
        if (next) { next->requestActivate(); }
        return next;
    }

    void mouse(QWindow& window, Qt::MouseButton button, QEvent::Type type)
    {
        qt_handleMouseEvent(&window, window.mapFromGlobal(QPointF(m_at)), m_at, m_buttons, button, type, m_held, m_time + m_ahead);
    }

    QElapsedTimer m_clock;
    int m_firstMove = 0;
    bool m_agrees = false;
    int m_ahead = 0;                                        ///< Of the clock by which Qt itself stamps a wheel, a key or a place of the pointer.
    int m_time = 0;                                         ///< When the event that is being handled was made.
    QList<std::function<void()>> m_coming;
    bool m_waits = false;
    bool m_looksAgain = false;
    bool m_holds = false;                                   ///< The window that was pressed has the pointer.
    bool m_hasMissed = false;                               ///< The pointer has come to another window meanwhile, or left one.
    QPoint m_at;
    Qt::MouseButtons m_buttons;
    Qt::KeyboardModifiers m_held;
    QPointer<QWindow> m_pressed;
};

class QtInput final : public Input
{
public:
    QtInput() : m_desk(new Desk) {}
    ~QtInput() override { delete m_desk; }

    QString name() const override { return u"Qt"_s; }
    void move(QPoint to) override { later([to](Desk& desk) { desk.move(to); }); }
    void button(int number, bool down) override { later([=](Desk& desk) { desk.button(number, down); }); }
    void wheel(int notches, bool sideways) override { later([=](Desk& desk) { desk.wheel(notches, sideways); }); }
    void key(int qtKey, bool down, bool repeat) override { later([=](Desk& desk) { desk.key(qtKey, down, repeat); }); }

private:
    /** A window system notes when something was done, however late the program gets round to it. */
    template <typename Work> void later(Work work)
    {
        const int made = m_desk->now();
        QMetaObject::invokeMethod(m_desk, [desk = m_desk, work, made] { desk->take([desk, work, made] { desk->setTime(made); work(*desk); }); }, Qt::QueuedConnection);
    }

    Desk* m_desk;                                           ///< Belongs to this. Made and deleted in the thread of the windows.
};

} // namespace

std::unique_ptr<Input> Input::inProcess()
{
    return std::make_unique<QtInput>();
}

} // namespace stress
