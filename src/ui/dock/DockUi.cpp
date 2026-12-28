/**
 * @file DockUi.cpp
 * @brief The dock: a handle at the screen edge while collapsed, a strip of apps and a resizable bubble while expanded.
 *
 * The windows exist only while the dock is active. This file says which of them are wanted and in which corner; a DockStage
 * puts them there, shows and hides them, and says when to measure again. An expanded dock stays until the user puts it away,
 * whatever has the focus: many windows that take it belong to what the user is doing here, such as a file dialog in the
 * browser's own process.
 *
 * The windows and their shapes are the program's. What stands in the strip and above the page are views of the active
 * theme, made again when it changes; the page and an open dialog stay.
 */
#include "boxes/Corners.h"
#include "core/Geometry.h"
#include "platform/dock/DockStage.h"
#include "ui/Format.h"
#include "ui/ThemeHost.h"
#include "ui/Windows.h"
#include "ui/controls/Button.h"
#include "ui/dialogs/Questions.h"
#include "ui/dialogs/ServiceDialog.h"
#include "ui/dock/DockPull.h"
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
#include <optional>
#include <utility>

namespace hub
{

namespace
{

constexpr int GripWidth = 6;         ///< The bubble's resizable border.
constexpr int OuterRadius = 12;
/** How far strip and bubble come in from the edge, as one shape. Their windows stand still: on Wayland the desktop has to agree
 *  to every move. So the bubble's window reaches this far below the strip, and what is in it moves. */
constexpr int DockWay = 12;

using geometry::onRight;
using geometry::onTop;

constexpr DockCorner FirstCorner = DockCorner::BottomLeft;

/** Around the screen. After the last one comes the first one again, on the next screen if there is one. */
DockCorner nextCorner(DockCorner corner)
{
    switch (corner)
    {
    case DockCorner::BottomLeft: return DockCorner::BottomRight;
    case DockCorner::BottomRight: return DockCorner::TopRight;
    case DockCorner::TopRight: return DockCorner::TopLeft;
    case DockCorner::TopLeft: break;
    }
    return FirstCorner;
}

using geometry::RoundCorners;

/** Draws a piece of the dock. `area`: where it is in its window, partly outside while it moves in. */
void paintGround(QWidget& window, const QRectF& area, const RoundCorners& corners, const QColor& colour)
{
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

/** The handle that brings the dock back. */
class TriggerHandle : public ShellButton
{
public:
    TriggerHandle() : ShellButton(nullptr), m_way(new Tween(this, [this](double) { shape(); }))
    {
        DockStage::dress(*this, false);
        setAttribute(Qt::WA_TranslucentBackground);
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

    /** Comes out of the screen's edge: leave() before it is shown, arrive() when it is. */
    void leave() { m_way->jump(0); }
    void arrive() { m_way->go(1, theme::current().motion().move, theme::current().motion().out); }

protected:
    void closeEvent(QCloseEvent* event) override { event->ignore(); }
    void resizeEvent(QResizeEvent*) override { shape(); }

    void paintEvent(QPaintEvent*) override
    {
        const Colours& c = theme::colours();
        const bool lit = underMouse() || hasFocus();
        paintGround(*this, area(), corners(), lit ? c.chosen : c.frame);
        QPainter painter(this);
        theme::fillRounded(painter, QRectF(area().x() + (width() - 3.0) / 2.0, height() / 2.0 - 16.0, 3.0, 32.0), 1.5, lit ? c.ink : c.quiet);
    }

private:
    RoundCorners corners() const { return { m_right, !m_right, m_right, !m_right }; }
    QRect area() const { return rect().translated(qRound((1.0 - m_way->value()) * (m_right ? width() : -width())), 0); }

    void shape()
    {
        cutCorners(*this, OuterRadius, corners(), area());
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
    std::function<void()> collapse;
    std::function<void()> escape;
    std::function<void()> toNextCorner;
    std::function<void(const DockPull&)> pullable; ///< The dock can be pulled to another corner by it.
    std::function<void(const QSize&, bool)> sized; ///< The bubble as the mouse wants it, and whether the button went up.
};

/** The narrow window with the apps. */
class StripWindow : public QWidget
{
public:
    StripWindow(HubActions& actions, const Asks& asks)
        : m_actions(actions), m_asks(asks), m_way(new Tween(this, [this](double) { shape(); }))
    {
        DockStage::dress(*this, false);                     // A click here leaves the keyboard with the page.
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_AlwaysShowToolTips);
        setWindowTitle(QStringLiteral("Comms Hub Dock"));
        setFocus();                                         // Not the first button: a click here must not end with a focus ring.
        m_asks.pullable(*new DockPull(*this));              // Its child.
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

    /** Comes out of the screen's edge: leave() before it is shown, arrive() when it is. */
    void leave() { m_way->jump(0); }
    void arrive() { m_way->go(1, theme::current().motion().slide, theme::current().motion().out); }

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
    void paintEvent(QPaintEvent*) override { paintGround(*this, area(), m_corners, theme::colours().frame); }

private:
    QRect area() const { return rect().translated(qRound((1.0 - m_way->value()) * (onRight(m_snapshot.settings.dockCorner) ? DockWay : -DockWay)), 0); }

    void shape()
    {
        m_view->setGeometry(area());
        cutCorners(*this, OuterRadius, m_corners, area());
        update();
    }

    void makeView()
    {
        m_view = theme::current().createDockStrip(m_actions, this);
        connect(m_view.get(), &DockStripView::activated, this, [this](const QString& id) { m_asks.select(id); });
        connect(m_view.get(), &DockStripView::triggered, this, [this](const panel::Action& action) { m_asks.perform(action); });
        connect(m_view.get(), &DockStripView::problemDismissed, this, [this] { m_asks.dismissProblem(); });
        connect(m_view.get(), &DockStripView::reloadRequested, this, [this] { m_actions.reload(false); });
        connect(m_view.get(), &DockStripView::nextCornerRequested, this, [this] { m_asks.toNextCorner(); });
        connect(m_view.get(), &DockStripView::fullWindowRequested, this, [this] { m_actions.enterFullMode(); });
        // A long list of apps leaves little of the ground, so the signs below it can be pulled at as well.
        for (SignButton* sign : m_view->findChildren<SignButton*>()) { m_asks.pullable(*new DockPull(*sign)); }
        m_view->setGeometry(area());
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
    BubbleEdge()
    {
        DockStage::dress(*this, false);
        setWindowFlag(Qt::WindowTransparentForInput);
        setObjectName(QStringLiteral("bubbleEdge"));
        setAttribute(Qt::WA_TranslucentBackground);
    }

    void setShape(const QRect& area, const RoundCorners& corners)
    {
        m_area = area;
        m_corners = corners;
        cutCorners(*this, OuterRadius, m_corners, m_area);
        update();
    }

protected:
    void closeEvent(QCloseEvent* event) override { event->ignore(); }
    void paintEvent(QPaintEvent*) override { paintGround(*this, m_area, m_corners, theme::colours().frame); }

private:
    QRect m_area;
    RoundCorners m_corners;
};

/** The page window of the dock. */
class BubbleWindow : public QWidget
{
public:
    BubbleWindow(HubActions& actions, const Asks& asks)
        : m_actions(actions), m_asks(asks), m_messages(new Messages(this)), m_grip(new Grip(this)), m_way(new Tween(this, [this](double) { place(); }))
    {
        DockStage::dress(*this, true);
        // Wayland does not cut a window to a shape, but every one can be see-through there.
        const bool cut = !QGuiApplication::platformName().startsWith(QLatin1String("wayland"));
        setAttribute(cut ? Qt::WA_OpaquePaintEvent : Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_AlwaysShowToolTips);            // It is not the active window before somebody clicks into it.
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
    /** The window for its smooth corners, which has to be the same size right below this one. */
    BubbleEdge& edge() { return m_edge; }

    void setCorners(const RoundCorners& corners)
    {
        m_corners = corners;
        shape();
    }

    /** Comes out from under the strip: leave() before it is shown, arrive() when it is. */
    void leave() { m_way->jump(0); }
    void arrive() { m_way->go(1, theme::current().motion().slide, theme::current().motion().out); }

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
        if (testAttribute(Qt::WA_TranslucentBackground)) { paintGround(*this, area(), m_corners, theme::colours().frame); }
        else { QPainter(this).fillRect(rect(), theme::colours().frame); }
    }

    void resizeEvent(QResizeEvent*) override { place(); }

    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() != Qt::LeftButton) { return; }
        m_edges = edgesAt(event->position().toPoint());
        if (m_edges) { m_way->jump(1); }
        m_startMouse = event->globalPosition().toPoint();
        m_startSize = area().size();
    }

    void mouseMoveEvent(QMouseEvent* event) override
    {
        // The dock follows the mouse itself: frameless windows get no system resizing on every platform.
        if (m_edges) { m_asks.sized(sizeAt(event->globalPosition().toPoint()), false); }
        else { showResizeCursor(edgesAt(event->position().toPoint())); }
    }

    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (event->button() != Qt::LeftButton || !m_edges) { return; }
        const QSize wanted = sizeAt(event->globalPosition().toPoint());
        m_edges = {};
        m_asks.sized(wanted, true);
    }

    void leaveEvent(QEvent*) override
    {
        if (!m_edges) { unsetCursor(); }
    }

    void hideEvent(QHideEvent*) override
    {
        if (std::exchange(m_edges, {})) { m_asks.sized(m_startSize, true); }
    }

private:
    /** The bubble in its window, which reaches below the strip. */
    QRect area() const
    {
        const bool right = onRight(m_snapshot.settings.dockCorner);
        const int way = qRound(m_way->value() * DockWay);
        return rect().adjusted(right ? 0 : DockWay, 0, right ? -DockWay : 0, 0).translated(right ? DockWay - way : way - DockWay, 0);
    }

    QSize sizeAt(const QPoint& mouse) const
    {
        const QPoint moved = mouse - m_startMouse;
        QSize wanted = m_startSize;
        if (m_edges.testFlag(Qt::RightEdge)) { wanted.rwidth() += moved.x(); }
        if (m_edges.testFlag(Qt::LeftEdge)) { wanted.rwidth() -= moved.x(); }
        if (m_edges.testFlag(Qt::BottomEdge)) { wanted.rheight() += moved.y(); }
        if (m_edges.testFlag(Qt::TopEdge)) { wanted.rheight() -= moved.y(); }
        return wanted;
    }

    /** Only the two sides away from the anchored screen corner can move. */
    Qt::Edges edgesAt(const QPoint& position) const
    {
        const DockCorner corner = m_snapshot.settings.dockCorner;
        constexpr int cornerReach = 18;
        const bool right = onRight(corner);
        const bool top = onTop(corner);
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

    void shape()
    {
        if (testAttribute(Qt::WA_OpaquePaintEvent)) { setShape(*this, geometry::roundRegion(area().size(), OuterRadius, m_corners).translated(area().topLeft())); }
        update();                                           // All of it: beside a page that moves, Qt leaves the border as it was.
        m_edge.setShape(area(), m_corners);
    }

    void place()
    {
        // The two sides at the screen's edge can't be pulled. Beside and below the page lies a border for it, so no page
        // is under a grip; the upper one lies over the bar, whose buttons begin further down.
        const Theme& theme = theme::current();
        const DockCorner corner = m_snapshot.settings.dockCorner;
        const bool right = onRight(corner);
        const QRect inner = area().adjusted(right ? GripWidth : 0, 0, right ? 0 : -GripWidth, -GripWidth);
        const int bar = theme.titleBarHeight();
        m_bar->setGeometry(inner.left(), 0, inner.width(), bar);
        m_frame->setGeometry(inner.left(), bar, inner.width(), std::max(0, inner.height() - bar));
        m_grip->setGeometry(area().left(), 0, area().width(), GripWidth);
        m_grip->setVisible(!onTop(corner));
        m_grip->raise();
        shape();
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
    QSize m_startSize;
    std::unique_ptr<BubbleBarView> m_bar;         ///< The theme's view.
    Messages* m_messages;                         // Children, owned by Qt's parent link.
    PageFrame* m_frame = nullptr;
    Grip* m_grip;
    Tween* m_way;                                 ///< 0: still partly under the strip, 1: there.
    BubbleEdge m_edge;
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
    DockUiImpl(HubActions& actions, DockStage& stage, QObject* parent) : DockUi(parent), m_actions(actions), m_stage(stage)
    {
        connect(&m_stage, &DockStage::changed, this, [this] { place(); });
        connect(&ThemeHost::instance(), &ThemeHost::changed, this, [this]
        {
            m_target.reset();                               // The sign that was being pulled at goes.
            if (m_trigger) { m_trigger->update(); }
            if (m_strip) { m_strip->remake(); }
            if (m_bubble) { m_bubble->remake(); }
            place();
        });
    }

    ~DockUiImpl() override
    {
        // Put away while they are whole: a pull ends with its window and asks for all the places once more.
        m_active = false;
        place();
        // No event loop may run after this, so the windows are destroyed here and not later.
        delete m_outline.release();
        delete m_trigger.release();
        delete m_strip.release();
        delete m_bubble.release();
    }

    void setActive(bool active, bool open) override
    {
        if (m_active == active) { return; }
        m_active = active;
        if (active)
        {
            if (open) { expand(); }
            else { collapse(); }
            return;
        }
        const bool wasExpanded = std::exchange(m_expanded, false);
        m_isAway = false;
        m_target.reset();
        m_pulled.reset();
        place();
        // The page goes back at once, not when the window is destroyed: the full window takes it next.
        if (m_bubble) { m_bubble->frame().area().showPage(nullptr); }
        m_page.clear();
        m_outline.reset();
        m_trigger.reset();
        m_strip.reset();
        m_bubble.reset();
        if (wasExpanded) { emit expandedChanged(false); }
    }

    void setAway(bool away) override
    {
        if (!m_active || std::exchange(m_isAway, away) == away) { return; }
        // The page has been in full screen with the keyboard, so it keeps that in here.
        const bool hadKeys = QGuiApplication::focusWindow();
        place();
        if (!away && m_expanded && hadKeys && !QGuiApplication::modalWindow()) { m_stage.keepKeys(); }
    }

    void call() override
    {
        if (!m_active) { return; }
        m_stage.call();
        expand();
    }

    void expand() override
    {
        if (!m_active || m_expanded) { return; }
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
        // The click that folded it may have brought the keyboard too late: with the page out of sight, Qt gave it to a button.
        else { m_bubble->frame().area().setFocus(Qt::OtherFocusReason); }
        arrive();
        emit expandedChanged(true);
    }

    void collapse() override
    {
        if (!m_active || (!m_expanded && m_trigger)) { return; }
        if (!m_trigger)
        {
            m_trigger.reset(new TriggerHandle);
            connect(m_trigger.get(), &QPushButton::clicked, this, [this] { expand(); });
            letPull(*new DockPull(*m_trigger));             // Its child.
        }
        const bool wasExpanded = std::exchange(m_expanded, false);
        m_trigger->leave();
        place();
        m_trigger->arrive();
        if (wasExpanded) { emit expandedChanged(false); }
    }

    bool isExpanded() const override { return m_expanded; }
    /** Nobody looks at the page behind another program's film. The page in our own full screen is this one. */
    QWidget* window() const override { return m_expanded && (m_isAway || m_bubble->isVisible()) ? m_bubble.get() : nullptr; }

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
        const bool pulled = !m_isSizing && m_pulled;        // What the mouse has wanted is in the settings now.
        m_snapshot = snapshot;
        if (m_strip) { m_strip->render(m_snapshot); }
        if (m_bubble) { m_bubble->render(m_snapshot); }
        if (pulled) { m_pulled.reset(); }
        m_stage.setHome(now.dockScreen);                    // Which may call place() by itself.
        if (!m_active || (!moved && !pulled)) { return; }
        if (turned && m_expanded) { arrive(); }
        else { place(); }
    }

    void showStatus(const QString& text, Tone tone, const StatusAction& action) override
    {
        // Folded up, nothing can be read. A failure waits for the user in the strip, everything else is over by then.
        if (window()) { m_bubble->messages().show(text, tone, action); }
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
        // Guarded: a window waiting to be deleted may outlive the dock, and a click on its way still reaches it.
        const QPointer<DockUiImpl> self(this);
        return {
            .select = [self](const QString& id) { if (self && self->m_bubble) { self->select(id); } },
            .perform = [self](const panel::Action& action) { if (self) { self->perform(action); } },
            .dismissProblem = [self] { if (self && self->m_strip) { self->m_problem.clear(); self->m_strip->setProblem({}); } },
            .collapse = [self] { if (self) { self->collapse(); } },
            .escape = [self] { if (self) { self->escape(); } },
            .toNextCorner = [self] { if (self && self->m_active) { self->toNextCorner(); } },
            .pullable = [self](const DockPull& pull) { if (self) { self->letPull(pull); } },
            .sized = [self](const QSize& wanted, bool done) { if (self && self->m_active) { self->pullSize(wanted, done); } },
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
        m_actions.selectService(id);
    }

    // ---- Another corner

    /** `on`: null for the screen it is on. */
    void moveTo(DockCorner corner, const QScreen* on)
    {
        HubSnapshot next = m_snapshot;
        next.settings.dockCorner = corner;
        if (on) { next.settings.dockScreen = ScreenWatch::idOf(*on); }
        render(next);                                       // Now, so that it does not go back for a moment.
        m_actions.changeSettings(next.settings);
    }

    /** With several screens, on to the next one after the last corner. */
    void toNextCorner()
    {
        const DockCorner corner = nextCorner(m_snapshot.settings.dockCorner);
        const QList<QScreen*> screens = QGuiApplication::screens();
        const bool isRound = corner == FirstCorner && screens.size() > 1;
        moveTo(corner, isRound ? screens.at((screens.indexOf(m_stage.screen()) + 1) % screens.size()) : nullptr);
    }

    void letPull(const DockPull& pull)
    {
        connect(&pull, &DockPull::moved, this, [this](const QPoint& mouse)
        {
            const DockSpot under = m_stage.spotAt(mouse);
            if (m_target == under) { return; }
            m_target = under;
            place();
        });
        connect(&pull, &DockPull::ended, this, [this](bool dropped)
        {
            const std::optional<DockSpot> target = std::exchange(m_target, {});
            place();
            if (dropped && target && target->screen) { moveTo(target->corner, target->screen); }
        });
    }

    void pullSize(const QSize& wanted, bool done)
    {
        const QScreen* const screen = m_stage.screen();
        if (!screen) { return; }
        const QRect area = m_stage.freeArea(*screen);
        m_isSizing = !done;
        m_pulled = geometry::clampBubble(wanted, area, stripWidth());
        place();
        if (done && *m_pulled != geometry::clampBubble(m_snapshot.settings.bubbleSize, area, stripWidth())) { emit bubbleResized(*m_pulled); }
    }

    // ---- Places

    static int stripWidth() { return theme::current().measure(theme::current().measures().dockStrip); }

    /** The strip first: what comes later is behind, and the bubble may only lag under the strip, not leave a gap. */
    void arrive()
    {
        m_strip->leave();
        m_bubble->leave();
        place();
        m_strip->arrive();
        m_bubble->arrive();
    }

    /** Which windows are wanted, and in which corner. All the rest is the stage's. */
    void place()
    {
        const QScreen* const screen = m_stage.screen();
        if (!m_active || m_isAway || !screen)
        {
            m_stage.arrange({});
            return;
        }
        const QRect area = m_stage.freeArea(*screen);
        const Settings& settings = m_snapshot.settings;
        const DockCorner corner = settings.dockCorner;
        const QRect strip = geometry::dockBounds(area, corner, settings.dockHeight, stripWidth());
        const auto piece = [](QWidget& window, const DockSpot& spot, const QRect& place, const QRect& in, bool takesKeys = false)
        {
            const QPoint inset(onRight(spot.corner) ? in.right() - place.right() : place.x() - in.x(),
                               onTop(spot.corner) ? place.y() - in.y() : in.bottom() - place.bottom());
            return DockStage::Piece { &window, spot, place.size(), inset, takesKeys };
        };
        const DockSpot here { nullptr, corner };
        QList<DockStage::Piece> pieces;
        std::optional<DockStage::Piece> outline;
        if (m_expanded)
        {
            const bool follows = !m_isSizing || m_stage.canPullLive();
            const QRect bubble = geometry::bubbleBounds(area, strip, corner, m_pulled && follows ? *m_pulled : settings.bubbleSize);
            const geometry::DockCorners corners = geometry::dockCorners(strip, bubble, corner, OuterRadius);
            const QRect window = bubble.adjusted(onRight(corner) ? 0 : -DockWay, 0, onRight(corner) ? DockWay : 0, 0);
            if (m_bubble->testAttribute(Qt::WA_OpaquePaintEvent)) { pieces.append(piece(m_bubble->edge(), here, window, area)); } // The lowest.
            pieces.append(piece(*m_bubble, here, window, area, true));
            pieces.append(piece(*m_strip, here, strip, area));
            m_strip->setCorners(corners.strip);
            m_bubble->setCorners(corners.bubble);
            if (m_pulled && !follows) { outline = piece(theOutline(), here, geometry::bubbleBounds(area, strip, corner, *m_pulled), area); }
        }
        else if (m_trigger)
        {
            m_trigger->setRight(onRight(corner));
            pieces.append(piece(*m_trigger, here, geometry::triggerBounds(area, corner, settings.dockHeight), area));
        }
        if (m_target && m_target->screen)
        {
            const QRect there = m_stage.freeArea(*m_target->screen);
            outline = piece(theOutline(), *m_target, geometry::dockBounds(there, m_target->corner, settings.dockHeight, stripWidth()), there);
        }
        if (outline) { pieces.append(*outline); }
        m_stage.arrange(pieces);
    }

    DockOutline& theOutline()
    {
        if (!m_outline) { m_outline.reset(new DockOutline); }
        return *m_outline;
    }

    HubActions& m_actions;
    DockStage& m_stage;
    HubSnapshot m_snapshot;                 ///< Kept while inactive, so new windows can be drawn at once.
    WindowPointer<TriggerHandle> m_trigger; ///< The windows exist only while the dock is active.
    WindowPointer<StripWindow> m_strip;
    WindowPointer<BubbleWindow> m_bubble;
    WindowPointer<DockOutline> m_outline;   ///< Made when something is pulled for the first time.
    QPointer<QWidget> m_page;               ///< Borrowed; remembered until the bubble exists.
    std::optional<PagePlaceholder> m_placeholder;
    QString m_problem;                      ///< A failure that nobody could read yet.
    std::optional<DockSpot> m_target;       ///< Where the dock would land that is being pulled.
    std::optional<QSize> m_pulled;          ///< The bubble as the mouse wants it, until the settings say the same.
    bool m_isSizing = false;                ///< The button is still down.
    bool m_active = false;
    bool m_expanded = false;
    bool m_isAway = false;                  ///< A page of the hub is in full screen.
};

} // namespace

DockUi* DockUi::create(HubActions& actions, DockStage& stage, QObject* parent)
{
    return new DockUiImpl(actions, stage, parent);
}

} // namespace hub
