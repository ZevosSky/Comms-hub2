/**
 * @file DockUi.cpp
 * @brief The dock: a handle at the screen edge while collapsed, a strip of apps and a resizable bubble while expanded.
 *
 * Port of electron/dockController.js and the dock views. The windows exist only while the dock is active. Nothing polls:
 * geometry follows screen signals, and collapsing follows focus changes.
 */
#include "core/Geometry.h"
#include "ui/Controls.h"
#include "ui/Format.h"
#include "ui/PageFrame.h"
#include "ui/ServiceDialog.h"
#include "ui/ServiceList.h"
#include "ui/Windows.h"

#include <QApplication>
#include <QBoxLayout>
#include <QCloseEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>

#include <algorithm>
#include <utility>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace hub
{

namespace
{

constexpr int CollapseDelayMs = 150; ///< Focus often passes through "no window" on its way to another of ours.
constexpr int GripWidth = 6;         ///< The bubble's resizable border.
constexpr Qt::WindowFlags UtilityFlags = Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::NoDropShadowWindowHint;

bool isRight(DockCorner corner) { return corner == DockCorner::TopRight || corner == DockCorner::BottomRight; }
bool isTop(DockCorner corner) { return corner == DockCorner::TopLeft || corner == DockCorner::TopRight; }

DockCorner nextCorner(DockCorner corner)
{
    switch (corner)
    {
    case DockCorner::BottomLeft: return DockCorner::BottomRight;
    case DockCorner::BottomRight: return DockCorner::TopRight;
    case DockCorner::TopRight: return DockCorner::TopLeft;
    case DockCorner::TopLeft: break;
    }
    return DockCorner::BottomLeft;
}

/** Whether the window the user works in belongs to this program. */
bool isOurProgramInFront()
{
    // A dialog, native ones included, or an open menu belongs to the dock even while it is a window of its own.
    if (QApplication::activeModalWidget() || QApplication::activePopupWidget()) { return true; }
#ifdef Q_OS_WIN
    // WebView2 keeps the keyboard focus in a window of its own process, which Qt cannot see; the top-level window is ours.
    const HWND front = GetForegroundWindow();
    DWORD process = 0;
    if (front && GetWindowThreadProcessId(front, &process) != 0) { return process == GetCurrentProcessId(); }
#endif
    return QGuiApplication::focusWindow() != nullptr;
}

/** A shape flat against the screen edge and rounded towards the desktop. */
QPainterPath edgeShape(const QRectF& area, double radius, bool right)
{
    // Extending the rounded rectangle past the edge leaves only its inner corners round.
    const QRectF extended = right ? area.adjusted(0.0, 0.0, radius, 0.0) : area.adjusted(-radius, 0.0, 0.0, 0.0);
    QPainterPath shape;
    shape.addRoundedRect(extended, radius, radius);
    QPainterPath visible;
    visible.addRect(area);
    return shape.intersected(visible);
}

/** The handle that brings the dock back. */
class TriggerHandle : public QPushButton
{
public:
    TriggerHandle()
    {
        setWindowFlags(UtilityFlags);
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        setAttribute(Qt::WA_Hover);
        setAutoDefault(true);
        setCursor(Qt::PointingHandCursor);
        setWindowTitle(QStringLiteral("Comms Hub Dock Trigger"));
        setAccessibleName(QStringLiteral("Open Comms Hub dock"));
        setToolTip(QStringLiteral("Open Comms Hub dock"));
    }

    void setRight(bool right)
    {
        if (m_right == right) { return; }
        m_right = right;
        update();
    }

protected:
    void closeEvent(QCloseEvent* event) override { event->ignore(); }

    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const bool lit = underMouse() || hasFocus();
        painter.setPen(QPen(lit ? theme::withAlpha(theme::Accent, 190) : theme::withAlpha(theme::Line, 110), 1.0));
        painter.setBrush(lit ? QColor(0x12, 0x3a, 0x57, 245) : theme::withAlpha(theme::TitleRow, 225));
        painter.drawPath(edgeShape(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 11.0, m_right));
        painter.setPen(Qt::NoPen);
        painter.setBrush(lit ? theme::Bright : theme::Accent);
        painter.drawRoundedRect(QRectF((width() - 3.0) / 2.0, height() / 2.0 - 16.0, 3.0, 32.0), 1.5, 1.5);
    }

private:
    bool m_right = false;
};

/** The narrow strip of apps. */
class DockStrip : public QWidget
{
public:
    DockStrip(HubActions& actions, QObject* context, const std::function<void(const QString&)>& select,
              const std::function<void(const QString&)>& edit)
        : QWidget(nullptr, UtilityFlags), m_actions(actions)
    {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        setWindowTitle(QStringLiteral("Comms Hub Dock"));
        auto* column = new QVBoxLayout(this);
        column->setContentsMargins(6, 10, 6, 10);
        column->setSpacing(5);
        auto* content = new QWidget;
        auto* stack = new QVBoxLayout(content);
        stack->setContentsMargins(0, 0, 0, 0);
        m_list = new ServiceList(ServiceList::Look::Dock, actions, content);
        stack->addWidget(m_list);
        stack->addStretch(1);
        auto* scroller = new IconScroller(content, this);
        column->addWidget(scroller, 1);

        const auto add = [&](Glyph glyph, const QString& name)
        {
            auto* button = new IconButton(glyph, name, name, { 44, 30 }, this, IconButton::Look::Outlined);
            column->addWidget(button, 0, Qt::AlignHCenter);
            return button;
        };
        IconButton* reload = add(Glyph::Reload, QStringLiteral("Reload app"));
        IconButton* corner = add(Glyph::Corner, QStringLiteral("Move dock to next corner"));
        IconButton* full = add(Glyph::Expand, QStringLiteral("Open full app"));
        connect(reload, &QPushButton::clicked, this, [this] { m_actions.reload(false); });
        connect(corner, &QPushButton::clicked, this, [this]
        {
            Settings settings = m_settings;
            settings.dockCorner = nextCorner(settings.dockCorner);
            m_actions.changeSettings(settings);
        });
        connect(full, &QPushButton::clicked, this, [this] { m_actions.enterFullMode(); });
        connect(m_list, &ServiceList::activated, context, select);
        connect(m_list, &ServiceList::editRequested, context, edit);
        connect(m_list, &ServiceList::revealRequested, scroller,
                [this, scroller](const QRect& area) { scroller->reveal(area.translated(m_list->pos())); });
    }

    void render(const HubSnapshot& snapshot)
    {
        if (isRight(m_settings.dockCorner) != isRight(snapshot.settings.dockCorner)) { update(); }
        m_settings = snapshot.settings;
        m_list->render(snapshot);
    }

protected:
    void closeEvent(QCloseEvent* event) override { event->ignore(); }

    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(theme::withAlpha(theme::Line, 70), 1.0));
        painter.setBrush(theme::withAlpha(theme::RailBase, 246));
        painter.drawPath(edgeShape(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 20.0, isRight(m_settings.dockCorner)));
    }

private:
    HubActions& m_actions;
    Settings m_settings;
    ServiceList* m_list; // Child, owned by Qt's parent link.
};

/** The page window of the dock. Opaque, because a native web view cannot draw into a see-through window. */
class BubbleWindow : public QWidget
{
public:
    /** What the window asks of the dock. */
    struct Callbacks
    {
        std::function<void()> collapse;
        std::function<void()> deactivated;
        std::function<void(const QSize&)> resized;
    };

    BubbleWindow(HubActions& actions, Callbacks callbacks)
        : QWidget(nullptr, UtilityFlags), m_actions(actions), m_callbacks(std::move(callbacks))
    {
        setAttribute(Qt::WA_OpaquePaintEvent);
        setMouseTracking(true);
        setWindowTitle(QStringLiteral("Comms Hub"));
        m_layout = new QVBoxLayout(this);
        m_layout->setSpacing(0);

        m_toolbar = new QWidget(this);
        m_toolbar->setFixedHeight(40);
        m_toolbar->setCursor(Qt::ArrowCursor);
        auto* row = new QHBoxLayout(m_toolbar);
        row->setContentsMargins(10, 0, 6, 0);
        row->setSpacing(4);
        m_picture = new ServicePicture(18, m_toolbar);
        m_name = new ElidedLabel(0.92, QColor(0xdb, 0xea, 0xfe), m_toolbar, QFont::DemiBold);
        m_name->setMaximumWidth(150);
        row->addWidget(m_picture);
        row->addSpacing(4);
        row->addWidget(m_name);
        row->addSpacing(6);
        m_tools = new QWidget(m_toolbar);
        auto* tools = new QHBoxLayout(m_tools);
        tools->setContentsMargins(0, 0, 0, 0);
        tools->setSpacing(4);
        const auto look = IconButton::Look::Outlined;
        m_back = new IconButton(Glyph::Back, QStringLiteral("Back"), QStringLiteral("Back (Alt+Left)"), { 28, 26 }, m_tools, look);
        auto* reload = new IconButton(Glyph::Reload, QStringLiteral("Reload"), QStringLiteral("Reload (Ctrl+R)"), { 28, 26 }, m_tools, look);
        m_zoom = new ZoomControl(m_tools);
        tools->addWidget(m_back);
        tools->addWidget(reload);
        tools->addWidget(m_zoom);
        row->addWidget(m_tools);
        m_status = new StatusPill(m_toolbar);
        row->addWidget(m_status, 1);
        auto* collapseButton = new IconButton(Glyph::Minimize, QStringLiteral("Collapse to dock"), QStringLiteral("Collapse (Esc)"),
                                              { 28, 26 }, m_toolbar, look);
        auto* full = new IconButton(Glyph::Expand, QStringLiteral("Open full app"), QStringLiteral("Open full app"), { 28, 26 }, m_toolbar, look);
        row->addWidget(collapseButton);
        row->addWidget(full);

        m_frame = new PageFrame(actions, QStringLiteral("Choose an app from the dock"), this);
        m_frame->setCursor(Qt::ArrowCursor);
        m_layout->addWidget(m_toolbar);
        m_layout->addWidget(m_frame, 1);
        applyMargins();
        m_frame->area().setFocus(); // Not the first button: a focus ring nobody asked for looks like a fault.

        connect(m_back, &QPushButton::clicked, this, [this] { m_actions.goBack(); });
        connect(reload, &QPushButton::clicked, this, [this] { m_actions.reload(false); });
        connect(m_zoom, &ZoomControl::zoomRequested, this, [this](double factor) { m_actions.setZoom(m_snapshot.activeId, factor); });
        connect(collapseButton, &QPushButton::clicked, this, [this] { m_callbacks.collapse(); });
        connect(full, &QPushButton::clicked, this, [this] { m_actions.enterFullMode(); });
        connect(&m_frame->area(), &PageArea::addRequested, this, [this] { editService(QString()); });
    }

    ~BubbleWindow() override
    {
        m_frame->area().showPage(nullptr); // Borrowed: give it back before any child is destroyed.
    }

    PageFrame& frame() { return *m_frame; }
    StatusPill& status() { return *m_status; }
    bool isResizing() const { return m_edges != Qt::Edges(); }

    void render(const HubSnapshot& snapshot)
    {
        const bool turned = m_snapshot.settings.dockCorner != snapshot.settings.dockCorner;
        m_snapshot = snapshot;
        if (turned) { applyMargins(); }
        const ServiceRow* active = m_snapshot.find(m_snapshot.activeId);
        if (active && !active->service.enabled) { active = nullptr; }
        m_picture->setVisible(active);
        m_tools->setVisible(active);
        m_name->setText(active ? active->service.name : QStringLiteral("Comms Hub"));
        if (active)
        {
            m_picture->setService(active->service, false);
            m_back->setEnabled(active->state.canGoBack);
            m_zoom->setZoom(active->service.zoom);
        }
        m_frame->render(m_snapshot);
        if (m_dialog) { m_dialog->render(m_snapshot); }
    }

    void editService(const QString& id)
    {
        if (m_dialog)
        {
            m_dialog->raise();
            m_dialog->activateWindow();
            return;
        }
        const ServiceRow* row = id.isEmpty() ? nullptr : m_snapshot.find(id);
        if (!id.isEmpty() && !row) { return; }
        m_dialog = new ServiceDialog(m_actions, row, this);
        m_dialog->open();
    }

protected:
    void closeEvent(QCloseEvent* event) override { event->ignore(); }

#ifdef Q_OS_WIN
    bool nativeEvent(const QByteArray& type, void* message, qintptr* result) override
    {
        // While the page has the keyboard, Qt sees no focus window at all and so no change when the user leaves.
        const auto* native = static_cast<const MSG*>(message);
        if (native->message == WM_ACTIVATE && LOWORD(native->wParam) == WA_INACTIVE) { m_callbacks.deactivated(); }
        return QWidget::nativeEvent(type, message, result);
    }
#endif

    void keyPressEvent(QKeyEvent* event) override
    {
        if (event->key() == Qt::Key_Escape && event->modifiers() == Qt::NoModifier) { m_callbacks.collapse(); }
        else { QWidget::keyPressEvent(event); }
    }

    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), theme::TitleRow);
        painter.setPen(QColor(0x2b, 0x3a, 0x52));
        painter.drawRect(rect().adjusted(0, 0, -1, -1));
    }

    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() != Qt::LeftButton) { return; }
        m_edges = edgesAt(event->position().toPoint());
        m_startMouse = event->globalPosition().toPoint();
        m_startGeometry = geometry();
    }

    void mouseMoveEvent(QMouseEvent* event) override
    {
        if (!isResizing())
        {
            showResizeCursor(edgesAt(event->position().toPoint()));
            return;
        }
        // The window follows the mouse itself: frameless windows get no system resizing on every platform.
        const QPoint moved = event->globalPosition().toPoint() - m_startMouse;
        QSize wanted = m_startGeometry.size();
        if (m_edges.testFlag(Qt::RightEdge)) { wanted.rwidth() += moved.x(); }
        if (m_edges.testFlag(Qt::LeftEdge)) { wanted.rwidth() -= moved.x(); }
        if (m_edges.testFlag(Qt::BottomEdge)) { wanted.rheight() += moved.y(); }
        if (m_edges.testFlag(Qt::TopEdge)) { wanted.rheight() -= moved.y(); }
        const QScreen* place = QGuiApplication::primaryScreen();
        if (!place) { return; }
        wanted = geometry::clampBubble(wanted, place->availableGeometry());
        QRect next(m_startGeometry.topLeft(), wanted);
        if (m_edges.testFlag(Qt::LeftEdge)) { next.moveRight(m_startGeometry.right()); }
        if (m_edges.testFlag(Qt::TopEdge)) { next.moveBottom(m_startGeometry.bottom()); }
        setGeometry(next);
    }

    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (event->button() != Qt::LeftButton || !isResizing()) { return; }
        m_edges = {};
        if (size() != m_startGeometry.size()) { m_callbacks.resized(size()); }
    }

    void leaveEvent(QEvent*) override
    {
        if (!isResizing()) { unsetCursor(); }
    }

    void hideEvent(QHideEvent*) override
    {
        m_edges = {};
    }

private:
    /** Only the two sides away from the anchored screen corner can move. */
    Qt::Edges edgesAt(const QPoint& position) const
    {
        const DockCorner corner = m_snapshot.settings.dockCorner;
        constexpr int cornerReach = 18;
        const bool right = isRight(corner);
        const bool top = isTop(corner);
        const int fromSide = right ? position.x() : width() - 1 - position.x();
        const int fromEnd = top ? height() - 1 - position.y() : position.y();
        const bool side = fromSide < GripWidth;
        const bool end = fromEnd < GripWidth;
        Qt::Edges edges;
        if (side || (end && fromSide < cornerReach)) { edges |= right ? Qt::LeftEdge : Qt::RightEdge; }
        if (end || (side && fromEnd < cornerReach)) { edges |= top ? Qt::BottomEdge : Qt::TopEdge; }
        return edges;
    }

    void showResizeCursor(Qt::Edges edges)
    {
        const bool horizontal = edges & (Qt::LeftEdge | Qt::RightEdge);
        const bool vertical = edges & (Qt::TopEdge | Qt::BottomEdge);
        if (horizontal && vertical)
        {
            const bool falling = edges == (Qt::TopEdge | Qt::LeftEdge) || edges == (Qt::BottomEdge | Qt::RightEdge);
            setCursor(falling ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor);
        }
        else if (horizontal) { setCursor(Qt::SizeHorCursor); }
        else if (vertical) { setCursor(Qt::SizeVerCursor); }
        else { unsetCursor(); }
    }

    void applyMargins()
    {
        const DockCorner corner = m_snapshot.settings.dockCorner;
        const bool right = isRight(corner);
        const bool top = isTop(corner);
        m_layout->setContentsMargins(right ? GripWidth : 1, top ? 1 : GripWidth, right ? 1 : GripWidth, top ? GripWidth : 1);
    }

    HubActions& m_actions;
    Callbacks m_callbacks;
    HubSnapshot m_snapshot;                       ///< Implicitly shared with the caller's copy.
    QPointer<ServiceDialog> m_dialog;             ///< Child that exists only while open.
    Qt::Edges m_edges;                            ///< Sides being dragged; none while idle.
    QPoint m_startMouse;
    QRect m_startGeometry;
    // Children, owned by Qt's parent link.
    QVBoxLayout* m_layout;
    QWidget* m_toolbar;
    QWidget* m_tools;
    ServicePicture* m_picture;
    ElidedLabel* m_name;
    IconButton* m_back;
    ZoomControl* m_zoom;
    StatusPill* m_status;
    PageFrame* m_frame;
};

/** Hides a window now and destroys it once its current event is over: the dock is often closed by its own button. */
struct DeleteLater
{
    void operator()(QWidget* window) const
    {
        window->hide();
        window->deleteLater();
    }
};
template <typename Window> using WindowPointer = std::unique_ptr<Window, DeleteLater>;

class DockUiImpl final : public DockUi
{
public:
    DockUiImpl(HubActions& actions, QObject* parent) : DockUi(parent), m_actions(actions)
    {
        m_collapseTimer.setSingleShot(true);
        m_collapseTimer.setInterval(CollapseDelayMs);
        connect(&m_collapseTimer, &QTimer::timeout, this, [this] { if (!isOurProgramInFront()) { collapse(); } });
        connect(qGuiApp, &QGuiApplication::focusWindowChanged, this, [this](QWindow* window)
        {
            if (window) { m_collapseTimer.stop(); }
            else { checkSoon(); }
        });
        connect(qGuiApp, &QGuiApplication::primaryScreenChanged, this, [this] { followScreen(); });
        followScreen();
    }

    ~DockUiImpl() override
    {
        // No event loop may run after this, so the windows are destroyed here and not later.
        delete m_trigger.release();
        delete m_strip.release();
        delete m_bubble.release();
    }

    void setActive(bool active) override
    {
        if (m_active == active) { return; }
        m_active = active;
        if (active)
        {
            expand();
            return;
        }
        const bool wasExpanded = std::exchange(m_expanded, false);
        m_collapseTimer.stop();
        // The page goes back at once, not when the window is destroyed: the full window takes it next.
        if (m_bubble) { m_bubble->frame().area().showPage(nullptr); }
        m_page.clear();
        m_trigger.reset();
        m_strip.reset();
        m_bubble.reset();
        if (wasExpanded) { emit expandedChanged(false); }
    }

    void expand() override
    {
        if (!m_active) { return; }
        if (m_expanded)
        {
            m_bubble->raise();
            m_bubble->activateWindow();
            return;
        }
        m_expanded = true;
        if (!m_strip)
        {
            m_strip.reset(new DockStrip(m_actions, this, [this](const QString& id) { select(id); },
                                        [this](const QString& id) { editService(id); }));
            m_strip->render(m_snapshot);
        }
        if (!m_bubble)
        {
            // Guarded: a window waiting to be deleted may outlive the dock.
            const QPointer<DockUiImpl> self(this);
            m_bubble.reset(new BubbleWindow(m_actions, { [self] { if (self) { self->collapse(); } }, [self] { if (self) { self->checkSoon(); } },
                                                         [self](const QSize& size) { if (self) { emit self->bubbleResized(size); } } }));
            m_bubble->render(m_snapshot);
            if (m_placeholder) { m_bubble->frame().area().showPlaceholder(*m_placeholder); }
            else if (m_page) { m_bubble->frame().area().showPage(m_page); }
        }
        place();
        m_strip->show();
        m_bubble->show();
        m_bubble->raise();
        m_bubble->activateWindow();
        if (m_trigger) { m_trigger->hide(); }
        emit expandedChanged(true);
    }

    void collapse() override
    {
        if (!m_active || (!m_expanded && m_trigger)) { return; }
        m_collapseTimer.stop();
        if (!m_trigger)
        {
            m_trigger.reset(new TriggerHandle);
            connect(m_trigger.get(), &QPushButton::clicked, this, [this] { expand(); });
        }
        const bool wasExpanded = std::exchange(m_expanded, false);
        place();
        m_trigger->show();
        if (m_strip) { m_strip->hide(); }
        if (m_bubble) { m_bubble->hide(); }
        if (wasExpanded) { emit expandedChanged(false); }
    }

    bool isExpanded() const override { return m_expanded; }
    QWidget* window() const override { return m_expanded ? m_bubble.get() : nullptr; }

    void showPage(QWidget* page) override
    {
        m_page = page;
        m_placeholder.reset();
        if (m_bubble) { m_bubble->frame().area().showPage(page); }
    }

    void showPlaceholder(const PagePlaceholder& content) override
    {
        m_placeholder = content;
        if (m_bubble) { m_bubble->frame().area().showPlaceholder(content); }
    }

    void render(const HubSnapshot& snapshot) override
    {
        const Settings& now = snapshot.settings;
        const Settings& before = m_snapshot.settings;
        const bool moved = now.dockCorner != before.dockCorner || now.dockHeight != before.dockHeight || now.bubbleSize != before.bubbleSize;
        m_snapshot = snapshot;
        if (m_strip) { m_strip->render(m_snapshot); }
        if (m_bubble) { m_bubble->render(m_snapshot); }
        if (moved && m_active) { place(); }
    }

    void showStatus(const QString& text, Tone tone, const StatusAction& action) override
    {
        if (m_bubble) { m_bubble->status().showMessage(text, tone, action); }
    }

    void openFind() override
    {
        if (m_expanded) { m_bubble->frame().openFind(); }
    }

    void setFindResult(int active, int total) override
    {
        if (m_bubble) { m_bubble->frame().setFindResult(active, total); }
    }

    void editService(const QString& id) override
    {
        if (!m_active) { return; }
        expand(); // The dialog belongs to the bubble.
        m_bubble->editService(id);
    }

private:
    /** Collapses in a moment unless one of our windows is in front by then. */
    void checkSoon()
    {
        if (m_expanded) { m_collapseTimer.start(); }
    }

    void select(const QString& id)
    {
        // A second click on the open app puts the dock away.
        if (id == m_snapshot.activeId)
        {
            collapse();
            return;
        }
        m_bubble->activateWindow();
        m_actions.selectService(id);
    }

    void followScreen()
    {
        if (m_screen) { disconnect(m_screen, nullptr, this, nullptr); }
        m_screen = QGuiApplication::primaryScreen();
        if (m_screen) { connect(m_screen, &QScreen::availableGeometryChanged, this, [this] { place(); }); }
        place();
    }

    void place()
    {
        if (!m_active || !m_screen) { return; }
        const QRect area = m_screen->availableGeometry();
        const Settings& settings = m_snapshot.settings;
        const QRect strip = geometry::dockBounds(area, settings.dockCorner, settings.dockHeight);
        if (m_strip)
        {
            m_strip->setFixedSize(strip.size());
            if (m_strip->pos() != strip.topLeft()) { m_strip->move(strip.topLeft()); }
        }
        if (m_bubble && !m_bubble->isResizing())
        {
            const QRect bubble = geometry::bubbleBounds(area, strip, settings.dockCorner, settings.bubbleSize);
            m_bubble->setMinimumSize(geometry::clampBubble(QSize(1, 1), area));
            if (m_bubble->geometry() != bubble) { m_bubble->setGeometry(bubble); }
        }
        if (m_trigger)
        {
            const QRect trigger = geometry::triggerBounds(area, settings.dockCorner, settings.dockHeight);
            m_trigger->setRight(isRight(settings.dockCorner));
            m_trigger->setFixedSize(trigger.size());
            if (m_trigger->pos() != trigger.topLeft()) { m_trigger->move(trigger.topLeft()); }
        }
    }

    HubActions& m_actions;
    HubSnapshot m_snapshot;                 ///< Kept while inactive, so new windows can be drawn at once.
    WindowPointer<TriggerHandle> m_trigger; ///< The three windows exist only while the dock is active.
    WindowPointer<DockStrip> m_strip;
    WindowPointer<BubbleWindow> m_bubble;
    QPointer<QWidget> m_page;               ///< Borrowed; remembered until the bubble exists.
    std::optional<PagePlaceholder> m_placeholder;
    QPointer<QScreen> m_screen;
    QTimer m_collapseTimer { this };        ///< Single shot after the focus left; idle otherwise.
    bool m_active = false;
    bool m_expanded = false;
};

} // namespace

DockUi* DockUi::create(HubActions& actions, QObject* parent)
{
    return new DockUiImpl(actions, parent);
}

} // namespace hub
