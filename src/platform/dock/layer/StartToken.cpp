/**
 * @file StartToken.cpp
 * @brief Asks a Wayland desktop to let the program that a press starts come to the front (xdg-activation).
 *
 * Qt can do this too, but only for its ordinary windows: the dock's have a shell of their own, and for these it answers with nothing.
 */
#include "LayerShell.h"
#include "Protocols.h"

#include <QtWaylandClient/private/qwaylanddisplay_p.h>
#include <QtWaylandClient/private/qwaylandinputdevice_p.h>
#include <QtWaylandClient/private/qwaylandintegration_p.h>
#include <QtWaylandClient/private/qwaylandwindow_p.h>

#include <QGuiApplication>
#include <QTimer>
#include <QWindow>

#include <algorithm>
#include <utility>

using QtWaylandClient::QWaylandDisplay;
using QtWaylandClient::QWaylandWindow;

namespace hub::layer
{

namespace
{

constexpr int PatienceMs = 500;                             ///< The program shall start, with or without.

/**
 * The window that the question is about. Some desktops say yes only to the one with the keyboard, which the dock's strip never has, and
 * others also to the one that was pressed. A menu or a sheet has closed by the time its press is acted on. Then it is `ours`.
 */
wl_surface* askingSurface(const QWaylandDisplay& display, const QWindow* ours)
{
    const QWindow* const withKeyboard = QGuiApplication::focusWindow();
    const QWaylandWindow* const last = display.lastInputWindow();
    const QWindow* const pressed = last ? last->window() : nullptr;
    for (const QWindow* window : { withKeyboard, pressed, ours })
    {
        if (!window || !window->isVisible() || window->type() == Qt::Popup) { continue; }
        const auto* const found = dynamic_cast<QWaylandWindow*>(window->handle());
        if (found && found->wlSurface()) { return found->wlSurface(); }
    }
    return nullptr;
}

/** One question. It goes with its answer, with the end of the patience or with the end of the program. */
class StartToken final : public QObject
{
public:
    StartToken(xdg_activation_v1* desktop, QWaylandDisplay& display, const QWindow* ours, std::function<void(const QString&)> answer)
        : m_answer(std::move(answer)), m_token(xdg_activation_v1_get_activation_token(desktop))
    {
        xdg_activation_token_v1_add_listener(m_token, &Listener, this);
        // Some desktops go by what the user has pressed last, and others by the window.
        if (auto* const device = display.lastInputDevice()) { xdg_activation_token_v1_set_serial(m_token, display.lastInputSerial(), device->wl_seat()); }
        if (wl_surface* const surface = askingSurface(display, ours)) { xdg_activation_token_v1_set_surface(m_token, surface); }
        xdg_activation_token_v1_commit(m_token);
        wl_display_flush(display.wl_display());
        QTimer::singleShot(PatienceMs, this, [this] { done({}); });
        connect(qGuiApp, &QCoreApplication::aboutToQuit, this, [this] { delete this; }); // Later the connection is gone.
    }
    ~StartToken() override { xdg_activation_token_v1_destroy(m_token); }

private:
    void done(const QString& token)
    {
        deleteLater();                                      // Not at once: this can be an event of its own object.
        const bool isNo = token.startsWith(QLatin1String("not-granted")); // KWin says it so, where others give a word that is good for nothing.
        if (m_answer) { std::exchange(m_answer, {})(isNo ? QString() : token); }
    }

    std::function<void(const QString&)> m_answer;
    xdg_activation_token_v1* m_token;

    static const xdg_activation_token_v1_listener Listener;
};

const xdg_activation_token_v1_listener StartToken::Listener = {
    .done = [](void* data, xdg_activation_token_v1*, const char* token) { static_cast<StartToken*>(data)->done(QString::fromUtf8(token)); },
};

} // namespace

} // namespace hub::layer

extern "C" Q_DECL_EXPORT bool commsHubStartToken(const char* qtVersion, const char* thisHeader, const QWindow* ours,
                                                std::function<void(const QString&)>&& answer)
{
    if (qstrcmp(qtVersion, QT_VERSION_STR) != 0 || qstrcmp(thisHeader, COMMSHUB_LAYER_HEADER) != 0) { return false; }
    const auto* const integration = QtWaylandClient::QWaylandIntegration::instance();
    if (!integration || !QGuiApplication::platformName().startsWith(QLatin1String("wayland"))) { return false; }
    QWaylandDisplay& display = *integration->display();
    const QList<QWaylandDisplay::RegistryGlobal> offers = display.globals();
    const auto offer = std::ranges::find(offers, QLatin1String(xdg_activation_v1_interface.name), &QWaylandDisplay::RegistryGlobal::interface);
    if (offer == offers.end()) { return false; }
    auto* const desktop = static_cast<xdg_activation_v1*>(wl_registry_bind(offer->registry, offer->id, &xdg_activation_v1_interface, 1));
    new hub::layer::StartToken(desktop, display, ours, std::move(answer));
    xdg_activation_v1_destroy(desktop);                     // Its questions live on.
    return true;
}
