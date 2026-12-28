/**
 * @file QuietArrival.cpp
 * @brief See QuietArrival.h.
 */
#include "boxes/QuietArrival.h"

#include <QEvent>
#include <QGuiApplication>
#include <QInputEvent>
#include <QTimer>
#include <QWidget>
#include <QWindow>

#if QT_CONFIG(xcb)
#include "boxes/X11Keys.h"

#include <QAbstractNativeEventFilter>

#include <utility>
#include <xcb/xcb.h>
#endif

namespace hub
{

using namespace Qt::StringLiterals;

#if QT_CONFIG(xcb)
namespace
{

/**
 * Qt itself asks the window manager to give every modal dialog the keyboard, and most do. The question says no until that is
 * dealt with; what the window manager does then is the user's wish. Nothing tells when it is, so that gets ample time. A click
 * into the question counts at once.
 */
class QuietArrival final : public QObject, private QAbstractNativeEventFilter
{
public:
    QuietArrival(QWidget& question, xcb_connection_t* x) : QObject(&question), m_question(question), m_x(x), m_window(quint32(question.winId()))
    {
        x11::acceptKeys(m_x, m_window, false, m_manager);
        question.installEventFilter(this);
        question.windowHandle()->installEventFilter(this);  // Presses reach only the window while the box holds them back.
        qGuiApp->installNativeEventFilter(this);
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (m_ended) { return false; }
        if (event->type() == QEvent::Hide && watched == &m_question) { end(); }
        if (watched == &m_question || (event->type() != QEvent::MouseButtonPress && event->type() != QEvent::TouchBegin)) { return false; }
        end();
        m_question.activateWindow();
        // Not every window manager listens to a wish. Checked and thrown away, or Qt would print an unexpected error.
        const auto time = quint32(static_cast<const QInputEvent*>(event)->timestamp());
        xcb_discard_reply(m_x, xcb_set_input_focus_checked(m_x, XCB_INPUT_FOCUS_PARENT, m_window, time).sequence);
        xcb_flush(m_x);
        return false;
    }

private:
    bool nativeEventFilter(const QByteArray&, void* message, qintptr*) override
    {
        const auto* const event = static_cast<const xcb_generic_event_t*>(message);
        const int type = event->response_type & 0x7F;
        if (type == XCB_CLIENT_MESSAGE)
        {
            const auto* const said = reinterpret_cast<const xcb_client_message_event_t*>(event);
            if (said->window != m_window || said->type != m_active) { return false; }
            QTimer::singleShot(1000, this, &QuietArrival::end);
            return true;                                    // Qt sees its own request and takes it for a yes (6.10 to 6.12).
        }
        // The user has gone to the window below, and Qt is about to hand the keyboard on to the question.
        if (type == XCB_FOCUS_IN && reinterpret_cast<const xcb_focus_in_event_t*>(event)->detail != XCB_NOTIFY_DETAIL_POINTER) { end(); }
        return false;
    }

    void end()
    {
        if (std::exchange(m_ended, true)) { return; }
        qGuiApp->removeNativeEventFilter(this);
        x11::acceptKeys(m_x, m_window, true, m_manager);
        deleteLater();
    }

    QWidget& m_question;
    xcb_connection_t* const m_x;                            ///< Qt's.
    const quint32 m_window;
    const QByteArray m_manager = x11::managerName(m_x);
    const quint32 m_active = x11::atom(m_x, "_NET_ACTIVE_WINDOW");
    bool m_ended = false;
};

} // namespace
#endif

bool mustWaitForUser()
{
    return !QGuiApplication::focusWindow() && QGuiApplication::platformName().startsWith("wayland"_L1);
}

void arriveQuietly([[maybe_unused]] QWidget& question)
{
#ifndef Q_OS_WIN
    if (!question.windowHandle()) { return; }
    const bool quiet = !QGuiApplication::focusWindow();
    question.windowHandle()->setProperty("_q_showWithoutActivating", quiet); // As Qt does for the attribute, but too early for a dialog.
#if QT_CONFIG(xcb)
    if (xcb_connection_t* const x = x11::connection(); quiet && x) { new QuietArrival(question, x); } // Its child.
#endif
#endif
}

} // namespace hub
