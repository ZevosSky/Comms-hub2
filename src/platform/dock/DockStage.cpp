/**
 * @file DockStage.cpp
 * @brief What all ways have in common: which screen, which place, whose keyboard.
 */
#include "platform/dock/DockStage.h"

#include "boxes/Sheet.h"
#include "core/Geometry.h"
#include "platform/dock/Stages.h"

#include <QApplication>
#include <QEvent>
#include <QInputEvent>
#include <QWindow>

#ifndef Q_OS_WIN
#include "platform/dock/WaylandOffers.h"
#endif

#include <algorithm>
#include <functional>
#include <optional>
#include <utility>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

/** The desktop's own file chooser: for Qt a dialog of this program that is not to be drawn, because another program does it. */
bool isElsewhere(const QWidget* window)
{
    return window && window->isWindow() && window->testAttribute(Qt::WA_DontShowOnScreen);
}

/** Calls `found` for every dialog of the program before it hears itself that it is shown. A page opens some from deep inside
 *  its own widgets, so looking at the windows of the dock and their children would not find all. */
class DialogWatch final : public QObject
{
public:
    explicit DialogWatch(std::function<void(QWidget&)> found) : m_found(std::move(found)) { qApp->installEventFilter(this); }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() != QEvent::Show || event->spontaneous()) { return false; }
        if (auto* const window = qobject_cast<QWidget*>(watched); window && window->windowType() == Qt::Dialog) { m_found(*window); }
        return false;
    }

private:
    std::function<void(QWidget&)> m_found;
};

} // namespace

QByteArray DockStage::platformForDock()
{
#ifndef Q_OS_WIN
    if (qEnvironmentVariableIsSet("QT_QPA_PLATFORM")) { return {}; } // The user has decided.
    const std::optional<QList<QByteArray>> offers = waylandOffers();
    if (offers && !offers->contains(LayerShellInterface) && hasXServer()) { return "xcb"_ba; }
#endif
    return {};
}

std::unique_ptr<DockStage> DockStage::create(ScreenWatch& screens, QString* problem)
{
    const QString platform = QGuiApplication::platformName();
    QString reason;
    std::unique_ptr<DockStage> stage;
#ifdef Q_OS_WIN
    if (platform == "windows"_L1) { stage = createWindowsStage(screens, reason); }
#else
    if (platform == "xcb"_L1) { stage = createX11Stage(screens, reason); }
    else if (platform.startsWith("wayland"_L1)) { stage = createLayerStage(screens, reason); }
#endif
    else { reason = desktopHasNoWay(); }
    if (problem) { *problem = reason; }
    return stage;
}

QString desktopHasNoWay()
{
    return u"This desktop does not let programs place their windows."_s;
}

void DockStage::dress(QWidget& window, bool takesKeys)
{
    Qt::WindowFlags flags = Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint;
#ifdef Q_OS_WIN
    flags |= Qt::WindowStaysOnTopHint;                      // On X11 the stage says it itself, not in the same way everywhere.
#endif
    if (!takesKeys) { flags |= Qt::WindowDoesNotAcceptFocus; }
    window.setWindowFlags(flags);
    window.setAttribute(Qt::WA_ShowWithoutActivating);
}

DockStage::DockStage(ScreenWatch& screens)
    // From now on also its other events, and right after this the one that it is shown.
    : m_dialogWatch(std::make_unique<DialogWatch>([this](QWidget& dialog) { if (isAboveDock(dialog)) { dialog.installEventFilter(this); } }))
{
    connect(&screens, &ScreenWatch::changed, this, &DockStage::followScreens);
    connect(qGuiApp, &QGuiApplication::focusWindowChanged, this, [this](const QWindow* now)
    {
        if (!now) { endCall(); }
    });
    followScreens();
}

/** Called over a film, the dock stays there as long as the user is in it. A click into the film sends it back. */
void DockStage::endCall()
{
    m_keysDue = false;
    if (std::exchange(m_called, false)) { refresh(); }
}

void DockStage::setHome(const ScreenId& home)
{
    if (std::exchange(m_home, home) != home) { followScreens(); }
}

void DockStage::followScreens()
{
    m_screen = ScreenWatch::find(m_home);
    if (!m_screen) { m_screen = QGuiApplication::primaryScreen(); }
    if (m_screen && m_screen->geometry().isEmpty()) { m_screen = nullptr; } // Qt's stand-in while there is no screen at all.
    screensChanged();
    emit changed();
}

DockSpot DockStage::spotAt(const QPoint& globalMouse) const
{
    QScreen* const under = QGuiApplication::screenAt(globalMouse);
    QScreen* const screen = under ? under : m_screen.get();
    if (!screen) { return {}; }
    return { screen, geometry::cornerAt(globalMouse, screen->geometry()) };
}

QRect DockStage::placeOf(const Piece& piece) const
{
    const QScreen* const screen = piece.spot.screen ? piece.spot.screen.get() : m_screen.get();
    if (!screen) { return {}; }
    const QRect area = freeArea(*screen);
    const QPoint last = area.topLeft() + QPoint(area.width(), area.height()) - piece.inset - QPoint(piece.size.width(), piece.size.height());
    const QPoint first = area.topLeft() + piece.inset;
    return { QPoint(geometry::onRight(piece.spot.corner) ? last.x() : first.x(), geometry::onTop(piece.spot.corner) ? first.y() : last.y()), piece.size };
}

void DockStage::arrange(const QList<Piece>& pieces)
{
    const bool wasOpen = keysWindow();
    m_pieces = pieces;
    for (const Piece& piece : pieces)
    {
        QWidget* const window = piece.window;
        if (m_known.contains(window)) { continue; }
        m_known.append(window);
        window->winId();                                    // The desktop has to be told about it before it is shown.
        window->installEventFilter(this);
        window->windowHandle()->installEventFilter(this);
        connect(window, &QObject::destroyed, this, [this, window]
        {
            m_known.removeOne(window);
            m_pieces.removeIf([window](const Piece& one) { return one.window == window; });
            forget(window);
        });
    }
    if (pieces.isEmpty() || (wasOpen && !keysWindow())) { m_called = m_keysDue = false; } // Folded is done with.
    refresh();
    if (keysWindow() && std::exchange(m_keysDue, false)) { keepKeys(); }
}

void DockStage::refresh()
{
    if (std::exchange(m_applying, true)) { m_again = true; return; }
    apply();
    m_applying = false;
    // Later and not in a loop: two sides that answer each other must not stop the program.
    if (std::exchange(m_again, false)) { QMetaObject::invokeMethod(this, &DockStage::refresh, Qt::QueuedConnection); }
}

QWidget* DockStage::keysWindow() const
{
    const auto found = std::ranges::find_if(m_pieces, &Piece::takesKeys);
    return found == m_pieces.end() ? nullptr : found->window;
}

void DockStage::call()
{
    if (m_pieces.isEmpty()) { return; }
    m_called = m_keysDue = true;
    if (!keysWindow()) { return; }                          // Folded: it is about to open, see arrange().
    refresh();
    if (std::exchange(m_keysDue, false)) { keepKeys(); }
}

void DockStage::keepKeys()
{
    if (QWidget* const window = keysWindow()) { giveKeys(*window, 0); }
}

QList<QWidget*> DockStage::openDialogs() const
{
    QList<QWidget*> open;
    for (const QPointer<QWidget>& one : m_dialogsShown) { if (one && one->isVisible()) { open.append(one); } }
    return open;
}

void DockStage::standBack(bool on)
{
    if (std::exchange(m_back, on) != on) { refresh(); }
}

/** Also one above another dialog. */
bool DockStage::isAboveDock(const QWidget& dialog) const
{
    for (const QWidget* below = dialog.parentWidget(); below; below = below->parentWidget())
    {
        below = below->window();
        if (m_known.contains(below)) { return true; }
    }
    return false;
}

bool DockStage::eventFilter(QObject* watched, QEvent* event)
{
    switch (event->type())
    {
    case QEvent::MouseButtonPress:
    case QEvent::TouchBegin:
        if (QWidget* window = keysWindow(); window && watched == window->windowHandle() && !qGuiApp->modalWindow() && qGuiApp->focusWindow() != watched)
        {
            giveKeys(*window, quint32(static_cast<QInputEvent*>(event)->timestamp()));
        }
        break;
    case QEvent::Show:
    {
        auto* const window = qobject_cast<QWidget*>(watched);
        if (!window || event->spontaneous() || window->windowType() != Qt::Dialog || !isAboveDock(*window)) { break; }
        emit dialogOpens();
        if (isElsewhere(window)) { standBack(true); break; }
        m_dialogsShown.removeIf([window](const QPointer<QWidget>& one) { return !one || one == window || !one->isVisible(); });
        m_dialogsShown.append(window);
        // Qt 6.12 leaves it out above tool windows, which the dock's are. The page could be used behind a dialog of its own then,
        // and no desktop would know which of the two belongs on top.
        window->windowHandle()->setTransientParent(window->parentWidget()->window()->windowHandle());
        // A sheet goes to its place while it handles this event.
        if (auto* sheet = qobject_cast<Sheet*>(window)) { connect(sheet, &Sheet::arriving, this, [this, sheet] { openSheet(*sheet); }, Qt::SingleShotConnection); }
        else { openSheet(*window); }
        break;
    }
    case QEvent::Hide:
        if (isElsewhere(qobject_cast<QWidget*>(watched))) { standBack(false); }
        break;
    default: break;
    }
    return QObject::eventFilter(watched, event);
}

} // namespace hub
