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
#include "core/Folders.h"
#include "platform/FirstGround.h"
#include "platform/dock/DockStage.h"
#include "ui/ClickRow.h"
#include "ui/Format.h"
#include "ui/RailModel.h"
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
#include <QTimer>

#include <algorithm>
#include <cmath>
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
using geometry::Stretch;

QPainterPath roundPath(const QRectF& area, double radius, const RoundCorners& corners)
{
    // Not more than Qt gives a narrow piece, or the squares would cover the beginning of its other corners.
    const double round = std::max(0.0, std::min({ radius, area.width() / 2, area.height() / 2 }));
    QPainterPath path;
    path.setFillRule(Qt::WindingFill);
    path.addRoundedRect(area, round, round);
    const auto square = [&](bool isRound, const QPointF& corner) { if (!isRound) { path.addRect(QRectF(corner, QSizeF(round, round))); } };
    square(corners.topLeft, area.topLeft());
    square(corners.topRight, area.topRight() - QPointF(round, 0));
    square(corners.bottomLeft, area.bottomLeft() - QPointF(0, round));
    square(corners.bottomRight, area.bottomRight() - QPointF(round, round));
    return path;
}

/** Where the line around the dock is interrupted, at both sides of a piece: at the screen's edge and where the other piece begins. */
struct Joints
{
    Stretch left;
    Stretch right;
};

/** A piece that stands at the edge of the screen, and touches the page along `other`. */
Joints jointsAtEdge(bool right, int height, const Stretch& other = {})
{
    const Stretch all { 0, height };
    return right ? Joints { other, all } : Joints { all, other };
}

/**
 * Draws a piece of the dock. `area`: where it is in its window, partly outside while it moves in.
 *
 * The windows behind it often have the same tone, and nothing else would say where one ends and the other begins. So a line
 * runs around all of the dock, within its edge. Inside of it there is none.
 */
void paintGround(QWidget& window, const QRectF& area, const RoundCorners& corners, const Joints& joints, const QColor& ground)
{
    constexpr double LineShare = .24;                       // Of the ink. As loud as other programs' own edges.
    // Whole pixels of the screen, and never more than the room beside the page.
    const double scale = window.devicePixelRatioF();
    const double line = std::max(1.0, std::floor(scale)) / scale;
    QPainter painter(&window);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillPath(roundPath(area, OuterRadius, corners), theme::mix(ground, theme::colours().ink, LineShare));
    painter.fillPath(roundPath(area.adjusted(line, line, -line, -line), OuterRadius - line, corners), ground);
    const auto open = [&](const Stretch& joint, double x)
    {
        if (joint.to - joint.from > 2 * line) { painter.fillRect(QRectF(x, area.top() + joint.from + line, line, joint.to - joint.from - 2 * line), ground); }
    };
    open(joints.left, area.left());
    open(joints.right, area.right() - line);
}

/** The handle that brings the dock back. A red dot on it says that something is unread. */
class TriggerHandle : public ShellButton
{
public:
    TriggerHandle() : ShellButton(nullptr), m_way(new Tween(this, [this](double) { update(); })), m_dot(new Tween(this, [this](double) { update(); }))
    {
        DockStage::dress(*this, false);
        setAttribute(Qt::WA_TranslucentBackground);
        setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_AlwaysShowToolTips);
        setWindowTitle(QStringLiteral("Comms Hub Dock Trigger"));
        setUnread(0);
    }

    void setUnread(int unread)
    {
        const QString words = rail::openDock(unread);
        setTexts(words, words);
        m_dot->go(unread > 0 ? 1 : 0, theme::current().motion().move, theme::current().motion().out);
    }

    void setRight(bool right)
    {
        if (m_right == right) { return; }
        m_right = right;
        shape();
    }

    /** While the dock is open: there, but not to be seen. Its shape stays: GNOME now and then misses that one has changed. */
    void setUnderStrip(bool under)
    {
        if (std::exchange(m_isUnderStrip, under) != under) { update(); }
    }

    /** Comes out of the screen's edge: leave() before it is shown, arrive() when it is. Only what is painted moves, so without a
     *  compositor it is there at once. */
    void leave() { m_way->jump(blendsWithScreen() ? 0 : 1); }
    void arrive() { m_way->go(1, theme::current().motion().move, theme::current().motion().out); }

protected:
    void closeEvent(QCloseEvent* event) override { event->ignore(); }
    void resizeEvent(QResizeEvent*) override { shape(); }

    void paintEvent(QPaintEvent*) override
    {
        const Colours& c = theme::colours();
        if (m_isUnderStrip)
        {
            // Not all desktops put the strip above it. Windows lets a click through where nothing at all is painted.
            QColor hidden = c.frame;
            if (blendsWithScreen()) { hidden.setAlpha(1); }
            QPainter(this).fillRect(rect(), hidden);
            return;
        }
        const bool lit = underMouse() || hasFocus();
        const QRect area = rect().translated(qRound((1.0 - m_way->value()) * (m_right ? width() : -width())), 0);
        paintGround(*this, area, corners(), jointsAtEdge(m_right, height()), lit ? c.picked : c.frame);
        QPainter painter(this);
        const QPointF middle = QRectF(area).center();
        theme::fillRounded(painter, QRectF(middle.x() - 1.5, middle.y() - 16.0, 3.0, 32.0), 1.5, lit ? c.ink : c.quiet);
        // On the dark ground the red of a count is made for the white figure in it, and too dim for a dot.
        const QColor red = theme::current().setting().dark ? theme::mix(c.red, c.ink, .2) : c.red;
        const double side = 8.0 * m_dot->value();
        const double above = std::max(6.0, middle.y() - 28.0);
        theme::fillRounded(painter, QRectF(middle.x() - side / 2, above - side / 2, side, side), side, red);
    }

private:
    RoundCorners corners() const { return { m_right, !m_right, m_right, !m_right }; }

    void shape()
    {
        cutCorners(*this, OuterRadius, corners());
        update();
    }

    Tween* m_way;                                 ///< Children. 0: still outside, 1: there.
    Tween* m_dot;                                 ///< 1: something is unread.
    bool m_isUnderStrip = false;
    bool m_right = false;
};

/** What the two windows ask of the dock. */
struct Asks
{
    std::function<void(const QString&)> select;
    std::function<void(const panel::Action&)> perform;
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

    void setCorners(const RoundCorners& corners, const Stretch& joint)
    {
        m_corners = corners;
        m_joint = joint;
        shape();
    }

    /** Comes out of the screen's edge: leave() before it is shown, arrive() when it is. */
    void leave() { m_way->jump(0); }
    void arrive() { m_way->go(1, theme::current().motion().slide, theme::current().motion().out); }

    void remake()
    {
        makeView();
        m_view->render(m_snapshot);
        update();
    }

protected:
    void closeEvent(QCloseEvent* event) override { event->ignore(); }
    void resizeEvent(QResizeEvent*) override { shape(); }
    void paintEvent(QPaintEvent*) override
    {
        paintGround(*this, area(), m_corners, jointsAtEdge(onRight(m_snapshot.settings.dockCorner), height(), m_joint), theme::colours().frame);
    }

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
        connect(m_view.get(), &DockStripView::nextCornerRequested, this, [this] { m_asks.toNextCorner(); });
        // A long list of apps leaves little of the ground, so the sign below it can be pulled at as well.
        for (SignButton* sign : m_view->findChildren<SignButton*>()) { m_asks.pullable(*new DockPull(*sign)); }
        m_view->setGeometry(area());
        m_view->show();
    }

    HubActions& m_actions;
    Asks m_asks;
    HubSnapshot m_snapshot;                       ///< Implicitly shared with the caller's copy.
    Tween* m_way;                                 ///< A child. 0: still outside the screen, 1: there.
    RoundCorners m_corners;
    Stretch m_joint;                              ///< Where the page's window begins.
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

    void setShape(const QRect& area, const RoundCorners& corners, const Joints& joints)
    {
        m_area = area;
        m_corners = corners;
        m_joints = joints;
        cutCorners(*this, OuterRadius, m_corners, m_area);
        update();
    }

protected:
    void closeEvent(QCloseEvent* event) override { event->ignore(); }
    void paintEvent(QPaintEvent*) override { paintGround(*this, m_area, m_corners, m_joints, theme::colours().frame); }

private:
    QRect m_area;
    RoundCorners m_corners;
    Joints m_joints;
};

/** The page window of the dock. */
class BubbleWindow : public QWidget
{
public:
    BubbleWindow(HubActions& actions, const Asks& asks)
        : m_actions(actions), m_asks(asks), m_messages(new Messages(this)), m_grip(new Grip(this)),
          m_ground(new FirstGround(this, [] { return theme::colours().frame; })), m_way(new Tween(this, [this](double) { place(); }))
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

    void setCorners(const RoundCorners& corners, const Stretch& joint)
    {
        m_corners = corners;
        m_joint = joint;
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
        if (!id.isEmpty() && !m_snapshot.find(id)) { return; }
        m_dialog = new ServiceDialog(m_actions, m_snapshot, id, screen()->availableGeometry().height() - 2 * ServiceDialog::Apart, this);
        m_dialog->open();
    }

protected:
    /** Once it is shown with a page in it, Qt paints everything but the place of the page. */
    bool nativeEvent(const QByteArray& type, void* message, qintptr* result) override
    {
        return m_ground->nativeEvent(message, result) || QWidget::nativeEvent(type, message, result);
    }

    bool event(QEvent* event) override
    {
        if (event->type() == QEvent::DevicePixelRatioChange) { place(); }
        else if (event->type() == QEvent::WindowBlocked) { letGo(); } // By a question.
        return QWidget::event(event);
    }

    void closeEvent(QCloseEvent* event) override { event->ignore(); }

    void keyPressEvent(QKeyEvent* event) override
    {
        if (event->key() == Qt::Key_Escape && event->modifiers() == Qt::NoModifier) { m_asks.escape(); }
        else { QWidget::keyPressEvent(event); }
    }

    void paintEvent(QPaintEvent*) override
    {
        if (!testAttribute(Qt::WA_TranslucentBackground)) { QPainter(this).fillRect(rect(), theme::colours().frame); }
        paintGround(*this, area(), m_corners, joints(), theme::colours().frame);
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

    void hideEvent(QHideEvent*) override { letGo(); }

private:
    /** The release will not come any more. */
    void letGo()
    {
        if (std::exchange(m_edges, {})) { m_asks.sized(m_startSize, true); }
    }

    /** From its place in the window, on its way out from under the strip. */
    int away() const
    {
        const int left = DockWay - qRound(m_way->value() * DockWay);
        return onRight(m_snapshot.settings.dockCorner) ? left : -left;
    }

    /** The bubble in its window, which reaches below the strip. */
    QRect area() const
    {
        const bool right = onRight(m_snapshot.settings.dockCorner);
        return rect().adjusted(right ? 0 : DockWay, 0, right ? -DockWay : 0, 0).translated(away(), 0);
    }

    Joints joints() const { return onRight(m_snapshot.settings.dockCorner) ? Joints { {}, m_joint } : Joints { m_joint, {} }; }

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
        m_edge.setShape(area(), m_corners, joints());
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
        // Above the strip the page would lie bare at the dock's edge: one pixel is for the line there. The size is that at rest,
        // so that the page keeps it on the way.
        const QRect page(inner.left() - away() + (right ? 0 : 1), bar, inner.width() - 1, std::max(0, inner.height() - bar));
        m_frame->setGeometry(geometry::wholePixels(page, devicePixelRatioF()).translated(away(), 0));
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
    FirstGround* m_ground;
    Tween* m_way;                                 ///< 0: still partly under the strip, 1: there.
    BubbleEdge m_edge;
    RoundCorners m_corners;
    Stretch m_joint;                              ///< Where the strip stands beside it.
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
        m_opening.setSingleShot(true);
        connect(&m_opening, &QTimer::timeout, this, [this] { place(); });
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
        m_opening.stop();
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
        if (m_stage.losesNewWindows()) { makeTrigger(); }
        if (!m_strip)
        {
            m_strip.reset(new StripWindow(m_actions, asks()));
            m_strip->render(m_snapshot);
        }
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
        makeTrigger();
        m_opening.stop();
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
        if (m_trigger) { m_trigger->setUnread(rail::unread(m_snapshot)); }
        if (m_strip) { m_strip->render(m_snapshot); }
        if (m_bubble) { m_bubble->render(m_snapshot); }
        if (pulled) { m_pulled.reset(); }
        m_stage.setHome(now.dockScreen);                    // Which may call place() by itself.
        if (!m_active || (!moved && !pulled)) { return; }
        if (turned && m_expanded) { arrive(); }
        else { place(); }
    }

    void showStatus(const QString& text, Tone tone, const StatusAction& action, const QString& about) override
    {
        // Folded up, nothing can be read: the application then says a failure in an alert, see HubApp::showStatus().
        if (window()) { m_bubble->messages().show(text, tone, action, about); }
    }

    bool hasStatus() const override { return m_bubble && m_bubble->messages().current(); }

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
        else if (const Folder* const folder = folders::byId(m_snapshot.folders, action.app))
        {
            askForName(window(), *folder, this, [this, id = folder->id](const QString& name) { perform({ panel::Verb::RenameFolder, id, name }); });
        }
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
        // A click on the open app puts the dock away. The second one of a double click has just opened it.
        if (id == m_snapshot.activeId)
        {
            if (ClickRow::current() == 1) { collapse(); }
            return;
        }
        m_actions.selectService(id);
    }

    void makeTrigger()
    {
        if (m_trigger) { return; }
        m_trigger.reset(new TriggerHandle);
        m_trigger->setUnread(rail::unread(m_snapshot));
        connect(m_trigger.get(), &QPushButton::clicked, this, [this] { openAtHandle(); });
        letPull(*new DockPull(*m_trigger), true);           // Its child.
    }

    /**
     * People double click on what stands at the edge of a screen. The second click comes when the desktop may not have drawn the
     * strip yet, and then it would go to another program, with the keyboard. So the handle stays that long, not to be seen. Where
     * the strip is there already, ClickRow keeps the click from the app that happens to be below it.
     */
    void openAtHandle()
    {
        if (!m_active || m_expanded) { return; }
        m_opening.start(QApplication::doubleClickInterval());
        expand();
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

    /** `opens`: whoever pulls at the handle and lets go near its corner has pulled the dock out. */
    void letPull(const DockPull& pull, bool opens = false)
    {
        connect(&pull, &DockPull::moved, this, [this](const QPoint& mouse)
        {
            const DockSpot under = m_stage.spotAt(mouse);
            if (m_target == under) { return; }
            m_target = under;
            place();
        });
        connect(&pull, &DockPull::ended, this, [this, opens](bool dropped)
        {
            const std::optional<DockSpot> target = std::exchange(m_target, {});
            place();
            if (!dropped || !target || !target->screen) { return; }
            if (opens && target->screen == m_stage.screen() && target->corner == m_snapshot.settings.dockCorner) { openAtHandle(); }
            else { moveTo(target->corner, target->screen); }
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
        const bool staysShown = m_active && m_trigger && m_stage.losesNewWindows();
        if (!m_active || !screen || (m_isAway && !staysShown))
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
        const auto handle = [&](bool underStrip)
        {
            m_trigger->setUnderStrip(underStrip);
            m_trigger->setRight(onRight(corner));
            return piece(*m_trigger, here, geometry::triggerBounds(area, corner, settings.dockHeight), area);
        };
        QList<DockStage::Piece> pieces;
        std::optional<DockStage::Piece> outline;
        if (m_isAway) { pieces.append(handle(true)); }
        else if (m_expanded)
        {
            const bool follows = !m_isSizing || m_stage.canPullLive();
            const QRect bubble = geometry::bubbleBounds(area, strip, corner, m_pulled && follows ? *m_pulled : settings.bubbleSize);
            const geometry::DockCorners corners = geometry::dockCorners(strip, bubble, corner, OuterRadius);
            const QRect window = bubble.adjusted(onRight(corner) ? 0 : -DockWay, 0, onRight(corner) ? DockWay : 0, 0);
            if (m_opening.isActive() || staysShown) { pieces.append(handle(true)); }
            if (m_bubble->testAttribute(Qt::WA_OpaquePaintEvent)) { pieces.append(piece(m_bubble->edge(), here, window, area)); } // The lowest.
            pieces.append(piece(*m_bubble, here, window, area, true));
            pieces.append(piece(*m_strip, here, strip, area));
            m_strip->setCorners(corners.strip, corners.stripJoint);
            m_bubble->setCorners(corners.bubble, corners.bubbleJoint);
            if (m_pulled && !follows) { outline = piece(theOutline(), here, geometry::bubbleBounds(area, strip, corner, *m_pulled), area); }
        }
        else if (m_trigger) { pieces.append(handle(false)); }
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
    std::optional<DockSpot> m_target;       ///< Where the dock would land that is being pulled.
    std::optional<QSize> m_pulled;          ///< The bubble as the mouse wants it, until the settings say the same.
    QTimer m_opening;                       ///< Runs while the click that opened it may become a double click.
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
