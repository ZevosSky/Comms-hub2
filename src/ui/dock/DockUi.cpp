/**
 * @file DockUi.cpp
 * @brief The dock: a handle at the screen edge while collapsed, a strip of apps and a resizable bubble while expanded.
 *
 * The windows exist only while the dock is active. Nothing polls: geometry follows screen signals. An expanded dock stays
 * until the user puts it away, whatever has the focus: many windows that take it belong to what the user is doing here,
 * such as a file dialog in the browser's own process.
 *
 * The windows and their shapes are the program's. What stands in the strip and above the page are views of the active
 * theme, made again when it changes; the page and an open dialog stay.
 */
#include "core/Geometry.h"
#include "ui/Format.h"
#include "ui/ThemeHost.h"
#include "ui/Windows.h"
#include "ui/controls/Button.h"
#include "ui/dialogs/Questions.h"
#include "ui/dialogs/ServiceDialog.h"
#include "ui/window/Messages.h"
#include "ui/window/PageFrame.h"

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

namespace hub
{

namespace
{

constexpr int GripWidth = 6;         ///< The bubble's resizable border.
constexpr int OuterRadius = 12;
constexpr int DockWay = 12;          ///< How far strip and bubble come in from the edge, as one shape.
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

using geometry::RoundCorners;

/** Draws what belongs to the screen's edge, `away` pixels on its way out of it, and gives the window that shape. */
void paintGround(QWidget& window, const RoundCorners& corners, int away, const QColor& colour)
{
    const QRectF area = QRectF(window.rect()).translated(away, 0);
    QPainterPath shape;
    shape.setFillRule(Qt::WindingFill);
    shape.addRoundedRect(area, OuterRadius, OuterRadius);
    const auto square = [&](bool round, const QPointF& corner) { if (!round) { shape.addRect(QRectF(corner, QSizeF(OuterRadius, OuterRadius))); } };
    square(corners.topLeft, area.topLeft());
    square(corners.topRight, area.topRight() - QPointF(OuterRadius, 0));
    square(corners.bottomLeft, area.bottomLeft() - QPointF(0, OuterRadius));
    square(corners.bottomRight, area.bottomRight() - QPointF(OuterRadius, OuterRadius));
    QPainter painter(&window);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillPath(shape, colour);
}

/** X11 can't promise a see-through window, which would have black corners there. */
void cutCorners(QWidget& window, const RoundCorners& corners, int away)
{
    if (QGuiApplication::platformName() != QLatin1String("xcb")) { return; }
    window.setMask(geometry::roundRegion(window.size(), OuterRadius, corners, true).translated(away, 0));
}

/** The handle that brings the dock back. */
class TriggerHandle : public ShellButton
{
public:
    TriggerHandle() : ShellButton(nullptr), m_way(new Tween(this, [this](double) { shape(); }))
    {
        setWindowFlags(UtilityFlags);
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_AlwaysShowToolTips);
        setWindowTitle(QStringLiteral("Comms Hub Dock Trigger"));
        setTexts(QStringLiteral("Open Comms Hub dock"), QStringLiteral("Open Comms Hub dock"));
    }

    void setRight(bool right)
    {
        if (m_right == right) { return; }
        m_right = right;
        shape();
    }

    /** Comes out of the screen's edge. */
    void arrive()
    {
        m_way->jump(0);
        show();
        m_way->go(1, theme::current().motion().move, theme::current().motion().out);
    }

protected:
    void closeEvent(QCloseEvent* event) override { event->ignore(); }
    void resizeEvent(QResizeEvent*) override { shape(); }

    void paintEvent(QPaintEvent*) override
    {
        const Colours& c = theme::colours();
        const bool lit = underMouse() || hasFocus();
        paintGround(*this, corners(), away(), lit ? c.chosen : c.frame);
        QPainter painter(this);
        theme::fillRounded(painter, QRectF((width() - 3.0) / 2.0 + away(), height() / 2.0 - 16.0, 3.0, 32.0), 1.5, lit ? c.ink : c.quiet);
    }

private:
    RoundCorners corners() const { return { m_right, !m_right, m_right, !m_right }; }
    int away() const { return qRound((1.0 - m_way->value()) * (m_right ? width() : -width())); }

    void shape()
    {
        cutCorners(*this, corners(), away());
        update();
    }

    Tween* m_way;                                 ///< A child. 0: still outside, 1: there.
    bool m_right = false;
};

/** What the two windows ask of the dock. */
struct Asks
{
    std::function<void(const QString&)> select;
    std::function<void(const panel::Action&)> perform;
    std::function<void()> dismissProblem;
    std::function<void()> toPage;                 ///< The keyboard goes back there.
    std::function<void()> collapse;
    std::function<void()> escape;
    std::function<void(const QSize&)> resized;
    std::function<void()> shaped;                 ///< The bubble has another size, also while it is being dragged.
};

/** The narrow window with the apps. */
class StripWindow : public QWidget
{
public:
    StripWindow(HubActions& actions, const Asks& asks)
        : QWidget(nullptr, UtilityFlags), m_actions(actions), m_asks(asks), m_way(new Tween(this, [this](double) { shape(); }))
    {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        setAttribute(Qt::WA_AlwaysShowToolTips);            // The bubble is the active one.
        setWindowTitle(QStringLiteral("Comms Hub Dock"));
        setFocus();                                         // Not the first button: a click here must not end with a focus ring.
        makeView();
    }

    void render(const HubSnapshot& snapshot)
    {
        m_snapshot = snapshot;
        m_view->render(m_snapshot);
    }

    void setCorners(const RoundCorners& corners)
    {
        m_corners = corners;
        shape();
    }

    /** Comes out of the screen's edge. The window stands still: beyond that edge there can be another screen. */
    void arrive()
    {
        m_way->jump(0);
        show();
        m_way->go(1, theme::current().motion().slide, theme::current().motion().out);
    }

    void setProblem(const QString& text)
    {
        m_problem = text;
        m_view->setProblem(text);
    }

    void remake()
    {
        makeView();
        m_view->render(m_snapshot);
        m_view->setProblem(m_problem);
        update();
    }

protected:
    void closeEvent(QCloseEvent* event) override { event->ignore(); }
    void resizeEvent(QResizeEvent*) override { shape(); }
    void paintEvent(QPaintEvent*) override { paintGround(*this, m_corners, away(), theme::colours().frame); }

private:
    int away() const { return qRound((1.0 - m_way->value()) * (isRight(m_snapshot.settings.dockCorner) ? DockWay : -DockWay)); }

    void shape()
    {
        m_view->setGeometry(rect().translated(away(), 0));
        cutCorners(*this, m_corners, away());
        update();
    }

    /** The click made this window the active one. Only somebody who goes through its buttons with Tab wants to stay. */
    void leaveKeyboard()
    {
        if (!focusWidget() || focusWidget() == this) { m_asks.toPage(); }
    }

    void makeView()
    {
        m_view = theme::current().createDockStrip(m_actions, this);
        connect(m_view.get(), &DockStripView::activated, this, [this](const QString& id) { m_asks.select(id); });
        connect(m_view.get(), &DockStripView::triggered, this, [this](const panel::Action& action)
        {
            leaveKeyboard();
            m_asks.perform(action);
        });
        connect(m_view.get(), &DockStripView::problemDismissed, this, [this]
        {
            leaveKeyboard();
            m_asks.dismissProblem();
        });
        connect(m_view.get(), &DockStripView::reloadRequested, this, [this]
        {
            leaveKeyboard();
            m_actions.reload(false);
        });
        connect(m_view.get(), &DockStripView::nextCornerRequested, this, [this]
        {
            leaveKeyboard();
            Settings settings = m_snapshot.settings;
            settings.dockCorner = nextCorner(settings.dockCorner);
            m_actions.changeSettings(settings);
        });
        connect(m_view.get(), &DockStripView::fullWindowRequested, this, [this] { m_actions.enterFullMode(); });
        m_view->setGeometry(rect().translated(away(), 0));
        m_view->show();
    }

    HubActions& m_actions;
    Asks m_asks;
    HubSnapshot m_snapshot;                       ///< Implicitly shared with the caller's copy.
    QString m_problem;
    Tween* m_way;                                 ///< A child. 0: still outside the screen, 1: there.
    RoundCorners m_corners;
    std::unique_ptr<DockStripView> m_view;
};

/** A border to pull at, above what would cover it. It shows nothing, and what happens in it goes on to its parent. */
class Grip : public QWidget
{
public:
    explicit Grip(QWidget* parent) : QWidget(parent)
    {
        setAttribute(Qt::WA_NoSystemBackground);
        setMouseTracking(true);
    }
};

/**
 * What makes the bubble's round corners smooth. That window is opaque, because a native web view cannot draw into a
 * see-through one, and a shape can only take whole pixels away from it. This one lies right below it and shows the others.
 */
class BubbleEdge : public QWidget
{
public:
    BubbleEdge() : QWidget(nullptr, UtilityFlags | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus)
    {
        setObjectName(QStringLiteral("bubbleEdge"));
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
    }

    void setCorners(const RoundCorners& corners)
    {
        m_corners = corners;
        cutCorners(*this, m_corners, 0);
        update();
    }

protected:
    void closeEvent(QCloseEvent* event) override { event->ignore(); }
    void paintEvent(QPaintEvent*) override { paintGround(*this, m_corners, 0, theme::colours().frame); }

private:
    RoundCorners m_corners;
};

/** The page window of the dock. */
class BubbleWindow : public QWidget
{
public:
    BubbleWindow(HubActions& actions, const Asks& asks)
        : QWidget(nullptr, UtilityFlags), m_actions(actions), m_asks(asks), m_messages(new Messages(this)),
          m_grip(new Grip(this)), m_way(new Tween(this, [this](double) { moveThere(); }))
    {
        setAttribute(Qt::WA_OpaquePaintEvent);
        setMouseTracking(true);
        setWindowTitle(QStringLiteral("Comms Hub"));
        m_frame = new PageFrame(actions, QStringLiteral("Choose an app from the dock"), this);
        m_frame->setCursor(Qt::ArrowCursor);
        m_frame->setFindInset(12);
        m_frame->area().setFocus(); // Not the first button: a focus ring nobody asked for looks like a fault.
        makeBar();
        connect(&m_frame->area(), &PageArea::addRequested, this, [this] { editService(QString()); });
        connect(m_messages, &Messages::changed, this, [this] { m_bar->showMessage(m_messages->current()); });
    }

    ~BubbleWindow() override
    {
        m_frame->area().showPage(nullptr); // Borrowed: give it back before any child is destroyed.
    }

    PageFrame& frame() { return *m_frame; }
    Messages& messages() { return *m_messages; }
    bool isResizing() const { return m_edges != Qt::Edges(); }

    void setPlace(const QRect& place)
    {
        m_place = place;
        if (!isResizing()) { moveThere(); }
    }

    void setCorners(const RoundCorners& corners)
    {
        m_corners = corners;
        setMask(geometry::roundRegion(size(), OuterRadius, m_corners));
        m_edge.setCorners(m_corners);
    }

    /** Comes out from under the strip. */
    void arrive()
    {
        m_way->jump(0);
        show();
        m_way->go(1, theme::current().motion().slide, theme::current().motion().out);
    }

    void render(const HubSnapshot& snapshot)
    {
        const bool turned = m_snapshot.settings.dockCorner != snapshot.settings.dockCorner;
        m_snapshot = snapshot;
        if (turned) { place(); }
        renderBar();
        m_frame->render(m_snapshot);
        if (m_dialog) { m_dialog->render(m_snapshot); }
    }

    void remake()
    {
        makeBar();
        renderBar();
        m_bar->showMessage(m_messages->current());
        m_frame->remake();
        place();
        update();
        m_edge.update();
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

    void keyPressEvent(QKeyEvent* event) override
    {
        if (event->key() == Qt::Key_Escape && event->modifiers() == Qt::NoModifier) { m_asks.escape(); }
        else { QWidget::keyPressEvent(event); }
    }

    void paintEvent(QPaintEvent*) override
    {
        QPainter(this).fillRect(rect(), theme::colours().frame);
    }

    void resizeEvent(QResizeEvent*) override
    {
        place();
        m_edge.resize(size());
        m_asks.shaped();
    }

    void moveEvent(QMoveEvent*) override { m_edge.move(pos()); }
    void showEvent(QShowEvent*) override { m_edge.show(); }  // First, so that it is the lower one.

    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() != Qt::LeftButton) { return; }
        m_edges = edgesAt(event->position().toPoint());
        if (isResizing()) { m_way->jump(1); }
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
        if (size() != m_startGeometry.size()) { m_asks.resized(size()); }
    }

    void leaveEvent(QEvent*) override
    {
        if (!isResizing()) { unsetCursor(); }
    }

    void hideEvent(QHideEvent*) override
    {
        m_edge.hide();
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

    void moveThere()
    {
        const int left = qRound((1.0 - m_way->value()) * (isRight(m_snapshot.settings.dockCorner) ? DockWay : -DockWay));
        const QRect there = m_place.translated(left, 0);
        if (geometry() != there) { setGeometry(there); }
    }

    void place()
    {
        // The two sides at the screen's edge can't be pulled. Beside and below the page lies a border for it, so no page
        // is under a grip; the upper one lies over the bar, whose buttons begin further down.
        const Theme& theme = theme::current();
        const DockCorner corner = m_snapshot.settings.dockCorner;
        const bool right = isRight(corner);
        const QRect inner = rect().adjusted(right ? GripWidth : 0, 0, right ? 0 : -GripWidth, -GripWidth);
        const int bar = theme.titleBarHeight();
        m_bar->setGeometry(inner.left(), 0, inner.width(), bar);
        m_frame->setGeometry(inner.left(), bar, inner.width(), std::max(0, inner.height() - bar));
        m_grip->setGeometry(0, 0, width(), GripWidth);
        m_grip->setVisible(!isTop(corner));
        m_grip->raise();
    }

    void makeBar()
    {
        m_bar = theme::current().createBubbleBar(this);
        m_bar->setCursor(Qt::ArrowCursor);
        connect(m_bar.get(), &BubbleBarView::triggered, this, [this](BubbleCommand command) { run(command); });
        connect(m_bar.get(), &BubbleBarView::messageAccepted, m_messages, &Messages::accept);
        connect(m_bar.get(), &BubbleBarView::messageDismissed, m_messages, &Messages::dismiss);
        m_bar->show();
        place();
    }

    void renderBar()
    {
        const ServiceRow* active = m_snapshot.find(m_snapshot.activeId);
        BubbleBarState state;
        if (active && active->service.enabled)
        {
            const double zoom = active->service.zoom;
            state = { .service = active->service, .name = active->service.name, .zoomPercent = qRound(zoom * 100),
                      .canZoomOut = zoom > format::ZoomMinimum + 0.001, .canZoomIn = zoom < format::ZoomMaximum - 0.001,
                      .canGoBack = active->state.canGoBack, .hasApp = true };
        }
        m_bar->render(state);
    }

    void run(BubbleCommand command)
    {
        const QString& id = m_snapshot.activeId;
        const auto zoom = [&](const QVariant& step) { panel::perform({ panel::Verb::Zoom, id, step }, m_snapshot, m_actions); };
        switch (command)
        {
        case BubbleCommand::Back: m_actions.goBack(); break;
        case BubbleCommand::Reload: m_actions.reload(false); break;
        case BubbleCommand::ZoomOut: zoom(-1); break;
        case BubbleCommand::ZoomIn: zoom(1); break;
        case BubbleCommand::ZoomReset: zoom({}); break;
        case BubbleCommand::Collapse: m_asks.collapse(); break;
        case BubbleCommand::FullWindow: m_actions.enterFullMode(); break;
        }
    }

    HubActions& m_actions;
    Asks m_asks;
    HubSnapshot m_snapshot;                       ///< Implicitly shared with the caller's copy.
    QPointer<ServiceDialog> m_dialog;             ///< Child that exists only while open.
    Qt::Edges m_edges;                            ///< Sides being dragged; none while idle.
    QPoint m_startMouse;
    QRect m_startGeometry;
    std::unique_ptr<BubbleBarView> m_bar;         ///< The theme's view.
    Messages* m_messages;                         // Children, owned by Qt's parent link.
    PageFrame* m_frame = nullptr;
    Grip* m_grip;
    Tween* m_way;                                 ///< 0: still partly under the strip, 1: there.
    BubbleEdge m_edge;
    QRect m_place;                                ///< Where it stands once it has arrived.
    RoundCorners m_corners;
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
        connect(qGuiApp, &QGuiApplication::primaryScreenChanged, this, [this] { followScreen(); });
        connect(&ThemeHost::instance(), &ThemeHost::changed, this, [this]
        {
            if (m_trigger) { m_trigger->update(); }
            if (m_strip) { m_strip->remake(); }
            if (m_bubble) { m_bubble->remake(); }
            place();
        });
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
            m_strip.reset(new StripWindow(m_actions, asks()));
            m_strip->render(m_snapshot);
        }
        m_strip->setProblem(m_problem);
        if (!m_bubble)
        {
            m_bubble.reset(new BubbleWindow(m_actions, asks()));
            m_bubble->render(m_snapshot);
            if (m_placeholder) { m_bubble->frame().area().showPlaceholder(*m_placeholder, m_page); }
            else if (m_page) { m_bubble->frame().area().showPage(m_page); }
        }
        place();
        arrive();
        m_bubble->raise();
        m_bubble->activateWindow();
        m_strip->raise();                                   // After that, because the active window comes to the front.
        if (m_trigger) { m_trigger->hide(); }
        emit expandedChanged(true);
    }

    void collapse() override
    {
        if (!m_active || (!m_expanded && m_trigger)) { return; }
        if (!m_trigger)
        {
            m_trigger.reset(new TriggerHandle);
            connect(m_trigger.get(), &QPushButton::clicked, this, [this] { expand(); });
        }
        const bool wasExpanded = std::exchange(m_expanded, false);
        place();
        m_trigger->arrive();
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

    void showPlaceholder(const PagePlaceholder& content, QWidget* coming) override
    {
        m_page = coming;
        m_placeholder = content;
        if (m_bubble) { m_bubble->frame().area().showPlaceholder(content, coming); }
    }

    void render(const HubSnapshot& snapshot) override
    {
        const Settings& now = snapshot.settings;
        const Settings& before = m_snapshot.settings;
        const bool turned = now.dockCorner != before.dockCorner;
        const bool moved = turned || now.dockHeight != before.dockHeight || now.bubbleSize != before.bubbleSize;
        m_snapshot = snapshot;
        if (m_strip) { m_strip->render(m_snapshot); }
        if (m_bubble) { m_bubble->render(m_snapshot); }
        if (!moved || !m_active) { return; }
        place();
        if (turned && m_expanded) { arrive(); }
    }

    void showStatus(const QString& text, Tone tone, const StatusAction& action) override
    {
        // Folded up, nothing can be read. A failure waits for the user in the strip, everything else is over by then.
        if (m_expanded && m_bubble) { m_bubble->messages().show(text, tone, action); }
        else if (tone == Tone::Error) { m_problem = format::singleLine(text); }
    }

    bool openFind() override
    {
        return !m_expanded || m_bubble->frame().openFind();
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
    Asks asks()
    {
        // Guarded: a window waiting to be deleted may outlive the dock.
        const QPointer<DockUiImpl> self(this);
        return {
            .select = [self](const QString& id) { if (self) { self->select(id); } },
            .perform = [self](const panel::Action& action) { if (self) { self->perform(action); } },
            .dismissProblem = [self] { if (self) { self->m_problem.clear(); self->m_strip->setProblem({}); } },
            .toPage = [self] { if (self && self->m_bubble) { self->m_bubble->activateWindow(); } },
            .collapse = [self] { if (self) { self->collapse(); } },
            .escape = [self] { if (self) { self->escape(); } },
            .resized = [self](const QSize& size) { if (self) { emit self->bubbleResized(size); } },
            .shaped = [self] { if (self) { self->shape(); } },
        };
    }

    void perform(const panel::Action& action)
    {
        if (panel::perform(action, m_snapshot, m_actions)) { return; }
        const ServiceRow* row = m_snapshot.find(action.app);
        if (action.verb == panel::Verb::Edit) { editService(action.app); }
        else if (action.verb == panel::Verb::Remove && row) { askToRemove(window(), m_actions, row->service); }
    }

    /** A key the page had no use for comes here too, but Escape there was meant for something in the page. */
    void escape()
    {
        const QWidget* focus = QApplication::focusWidget();
        const bool inPage = m_page && focus && (focus == m_page || m_page->isAncestorOf(focus));
        if (!inPage) { collapse(); }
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

    /** The strip first: what comes later is behind, and the bubble may only lag under the strip, not leave a gap. */
    void arrive()
    {
        m_strip->arrive();
        m_bubble->arrive();
    }

    void place()
    {
        if (!m_active || !m_screen) { return; }
        const QRect area = m_screen->availableGeometry();
        const Settings& settings = m_snapshot.settings;
        const Theme& theme = theme::current();
        const int width = theme.measure(theme.measures().dockStrip);
        const QRect strip = geometry::dockBounds(area, settings.dockCorner, settings.dockHeight, width);
        if (m_strip)
        {
            m_strip->setFixedSize(strip.size());
            if (m_strip->pos() != strip.topLeft()) { m_strip->move(strip.topLeft()); }
        }
        if (m_bubble)
        {
            m_bubble->setMinimumSize(geometry::clampBubble(QSize(1, 1), area));
            m_bubble->setPlace(geometry::bubbleBounds(area, strip, settings.dockCorner, settings.bubbleSize));
        }
        shape();
        if (m_trigger)
        {
            const QRect trigger = geometry::triggerBounds(area, settings.dockCorner, settings.dockHeight);
            m_trigger->setRight(isRight(settings.dockCorner));
            m_trigger->setFixedSize(trigger.size());
            if (m_trigger->pos() != trigger.topLeft()) { m_trigger->move(trigger.topLeft()); }
        }
    }

    void shape()
    {
        if (!m_strip || !m_bubble) { return; }
        const geometry::DockCorners corners = geometry::dockCorners(m_strip->geometry(), m_bubble->geometry(), m_snapshot.settings.dockCorner, OuterRadius);
        m_strip->setCorners(corners.strip);
        m_bubble->setCorners(corners.bubble);
    }

    HubActions& m_actions;
    HubSnapshot m_snapshot;                 ///< Kept while inactive, so new windows can be drawn at once.
    WindowPointer<TriggerHandle> m_trigger; ///< The three windows exist only while the dock is active.
    WindowPointer<StripWindow> m_strip;
    WindowPointer<BubbleWindow> m_bubble;
    QPointer<QWidget> m_page;               ///< Borrowed; remembered until the bubble exists.
    std::optional<PagePlaceholder> m_placeholder;
    QString m_problem;                      ///< A failure that nobody could read yet.
    QPointer<QScreen> m_screen;
    bool m_active = false;
    bool m_expanded = false;
};

} // namespace

DockUi* DockUi::create(HubActions& actions, QObject* parent)
{
    return new DockUiImpl(actions, parent);
}

} // namespace hub
