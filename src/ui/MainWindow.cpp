/**
 * @file MainWindow.cpp
 * @brief The full window: title row, rail, optional settings sidebar and the selected page.
 */
#include "core/Geometry.h"
#include "ui/Controls.h"
#include "ui/Format.h"
#include "ui/PageFrame.h"
#include "ui/Rail.h"
#include "ui/ServiceDialog.h"
#include "ui/Sidebar.h"
#include "ui/Windows.h"

#include <QBoxLayout>
#include <QCloseEvent>
#include <QPainter>

namespace hub
{

namespace
{

constexpr int PlacementDelayMs = 400;

/** App name, navigation, zoom, find, status and the dock button. */
class TitleRow : public QWidget
{
public:
    TitleRow(HubActions& actions, PageFrame& frame, QWidget* parent) : QWidget(parent)
    {
        setFixedHeight(theme::TitleRowHeight);
        auto* row = new QHBoxLayout(this);
        row->setContentsMargins(16, 0, 14, 1);
        row->setSpacing(8);

        m_picture = new ServicePicture(20, this);
        m_name = new ElidedLabel(1.0, QColor(0xdb, 0xea, 0xfe), this, QFont::DemiBold);
        m_name->setMaximumWidth(200);
        row->addWidget(m_picture);
        row->addWidget(m_name);
        row->addSpacing(4);

        m_tools = new QWidget(this);
        auto* tools = new QHBoxLayout(m_tools);
        tools->setContentsMargins(0, 0, 0, 0);
        tools->setSpacing(2);
        const auto add = [&](Glyph glyph, const QString& name, const QString& tip)
        {
            auto* button = new IconButton(glyph, name, tip, { 30, 28 }, m_tools);
            tools->addWidget(button);
            return button;
        };
        m_back = add(Glyph::Back, QStringLiteral("Back"), QStringLiteral("Back (Alt+Left)"));
        m_forward = add(Glyph::Forward, QStringLiteral("Forward"), QStringLiteral("Forward (Alt+Right)"));
        m_home = add(Glyph::Home, QStringLiteral("Home"), QStringLiteral("Home"));
        m_reload = add(Glyph::Reload, QStringLiteral("Reload"), QStringLiteral("Reload (Ctrl+R)"));
        m_find = add(Glyph::Search, QStringLiteral("Find in page"), QStringLiteral("Find in page (Ctrl+F)"));
        m_find->setCheckable(false);
        tools->addSpacing(8);
        m_zoom = new ZoomControl(m_tools);
        tools->addWidget(m_zoom);
        row->addWidget(m_tools);

        m_status = new StatusPill(this);
        row->addWidget(m_status, 1);

        m_dock = makeButton(QStringLiteral("Dock mode"), "compact", this);
        m_dock->setIcon(glyphIcon(Glyph::Dock, QColor(0xc7, 0xec, 0xff)));
        m_dock->setIconSize({ 16, 16 });
        row->addWidget(m_dock);

        connect(m_back, &QPushButton::clicked, this, [&actions] { actions.goBack(); });
        connect(m_forward, &QPushButton::clicked, this, [&actions] { actions.goForward(); });
        connect(m_home, &QPushButton::clicked, this, [&actions] { actions.goHome(); });
        connect(m_reload, &QPushButton::clicked, this, [&actions] { actions.reload(false); });
        connect(m_find, &QPushButton::clicked, &frame, [&frame]
        {
            if (frame.isFindOpen()) { frame.closeFind(); }
            else { frame.openFind(); }
        });
        connect(&frame, &PageFrame::findToggled, this, [this](bool open) { m_find->setHighlighted(open); });
        connect(m_zoom, &ZoomControl::zoomRequested, this, [this, &actions](double factor) { actions.setZoom(m_activeId, factor); });
        connect(m_dock, &QPushButton::clicked, this, [&actions] { actions.enterDockMode(); });
    }

    void render(const HubSnapshot& snapshot)
    {
        const ServiceRow* active = snapshot.find(snapshot.activeId);
        if (active && !active->service.enabled) { active = nullptr; }
        m_activeId = active ? active->service.id : QString();
        m_picture->setVisible(active);
        m_tools->setVisible(active);
        m_name->setText(active ? active->service.name : QStringLiteral("Comms Hub"));
        if (active)
        {
            m_picture->setService(active->service, false);
            m_back->setEnabled(active->state.canGoBack);
            m_forward->setEnabled(active->state.canGoForward);
            m_zoom->setZoom(active->service.zoom);
        }
        const QString text = snapshot.dockSupported ? QStringLiteral("Dock mode") : QStringLiteral("Dock unavailable");
        if (m_dock->text() != text) { m_dock->setText(text); }
        m_dock->setEnabled(snapshot.dockSupported);
        const QString tip = snapshot.dockSupported ? QStringLiteral("Switch to the floating dock")
                                                   : format::toolTip(snapshot.dockUnavailableReason);
        if (m_dock->toolTip() != tip) { m_dock->setToolTip(tip); }
    }

    StatusPill& status() { return *m_status; }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), theme::TitleRow);
        painter.fillRect(0, height() - 1, width(), 1, theme::withAlpha(theme::Line, 32));
    }

private:
    QString m_activeId;
    // Children, owned by Qt's parent link.
    ServicePicture* m_picture;
    ElidedLabel* m_name;
    QWidget* m_tools;
    IconButton* m_back;
    IconButton* m_forward;
    IconButton* m_home;
    IconButton* m_reload;
    IconButton* m_find;
    ZoomControl* m_zoom;
    StatusPill* m_status;
    QPushButton* m_dock;
};

class MainWindowImpl final : public MainWindow
{
public:
    explicit MainWindowImpl(HubActions& actions) : m_actions(actions)
    {
        setWindowTitle(QStringLiteral("Comms Hub"));
        setMinimumSize(geometry::MainMinimum);
        resize(geometry::MainDefault);
        setAttribute(Qt::WA_OpaquePaintEvent);

        auto* outer = new QVBoxLayout(this);
        outer->setContentsMargins(0, 0, 0, 0);
        outer->setSpacing(0);
        m_frame = new PageFrame(actions, QStringLiteral("Choose an app from the left rail"), this);
        m_title = new TitleRow(actions, *m_frame, this);
        outer->addWidget(m_title);
        m_body = new QHBoxLayout;
        m_body->setSpacing(0);
        m_rail = new Rail(actions, this);
        m_body->addWidget(m_rail);
        m_body->addWidget(m_frame, 1);
        outer->addLayout(m_body, 1);
        m_frame->area().setFocus(); // Not the first button: a focus ring nobody asked for looks like a fault.

        connect(m_rail, &Rail::addRequested, this, [this] { editService(QString()); });
        connect(m_rail, &Rail::editRequested, this, [this](const QString& id) { editService(id); });
        connect(m_rail, &Rail::settingsToggled, this, [this] { toggleSidebar(); });
        connect(&m_frame->area(), &PageArea::addRequested, this, [this] { editService(QString()); });

        m_placementTimer.setSingleShot(true);
        m_placementTimer.setInterval(PlacementDelayMs);
        connect(&m_placementTimer, &QTimer::timeout, this, [this]
        {
            // Minimised and full-screen bounds are not what the user wants back next launch.
            if (isVisible() && !isMinimized() && !isFullScreen())
            {
                emit placementChanged(isMaximized() ? normalGeometry() : geometry(), isMaximized());
            }
        });
    }

    ~MainWindowImpl() override
    {
        m_frame->area().showPage(nullptr); // Borrowed: give it back before any child is destroyed.
    }

    void showPage(QWidget* page) override { m_frame->area().showPage(page); }
    void showPlaceholder(const PagePlaceholder& content) override { m_frame->area().showPlaceholder(content); }
    void showStatus(const QString& text, Tone tone, const StatusAction& action) override
    {
        m_title->status().showMessage(text, tone, action);
    }
    void openFind() override { m_frame->openFind(); }
    void setFindResult(int active, int total) override { m_frame->setFindResult(active, total); }

    void render(const HubSnapshot& snapshot) override
    {
        m_snapshot = snapshot;
        m_rendered = true;
        m_title->render(m_snapshot);
        m_rail->render(m_snapshot);
        m_frame->render(m_snapshot);
        syncSidebar();
        if (m_sidebar) { m_sidebar->render(m_snapshot); }
        if (m_dialog) { m_dialog->render(m_snapshot); }
    }

    void editService(const QString& id) override
    {
        if (m_dialog)
        {
            // Never throw away what the user typed; bring the open dialog forward instead.
            m_dialog->raise();
            m_dialog->activateWindow();
            return;
        }
        const ServiceRow* row = id.isEmpty() ? nullptr : m_snapshot.find(id);
        if (!id.isEmpty() && !row) { return; }
        m_dialog = new ServiceDialog(m_actions, row, this);
        m_dialog->open();
    }

    bool isSidebarOpen() const override { return !m_sidebar.isNull(); }

    void toggleSidebar() override
    {
        if (m_narrow)
        {
            // Too little room to keep it open for good: this choice lasts for the session and is not saved.
            m_sessionOpen = !m_sessionOpen;
            syncSidebar();
            return;
        }
        Settings settings = m_snapshot.settings;
        settings.sidebarCollapsed = !settings.sidebarCollapsed;
        m_actions.changeSettings(settings);
    }

protected:
    void closeEvent(QCloseEvent* event) override
    {
        event->ignore();
        emit closeRequested();
    }

    void resizeEvent(QResizeEvent* event) override
    {
        MainWindow::resizeEvent(event);
        syncSidebar();
        m_placementTimer.start();
    }

    void moveEvent(QMoveEvent* event) override
    {
        MainWindow::moveEvent(event);
        m_placementTimer.start();
    }

    void changeEvent(QEvent* event) override
    {
        MainWindow::changeEvent(event);
        if (event->type() == QEvent::WindowStateChange) { m_placementTimer.start(); }
    }

    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        QLinearGradient background(0, 0, 0, height());
        background.setColorAt(0.0, theme::GradientTop);
        background.setColorAt(1.0, theme::GradientBottom);
        painter.fillRect(rect(), background);
    }

private:
    /** Wide windows follow the saved preference. Narrow ones start with the sidebar hidden, and a change of the
     *  preference (Ctrl+, in another place) counts as a toggle there. */
    void syncSidebar()
    {
        if (!m_rendered) { return; }
        const bool narrow = width() < theme::NarrowWidth;
        const bool savedOpen = !m_snapshot.settings.sidebarCollapsed;
        if (narrow != m_narrow) { m_sessionOpen = false; }
        else if (narrow && savedOpen != m_savedOpen) { m_sessionOpen = !m_sessionOpen; }
        m_narrow = narrow;
        m_savedOpen = savedOpen;

        const bool open = narrow ? m_sessionOpen : savedOpen;
        if (open == !m_sidebar.isNull()) { return; }
        if (open)
        {
            m_sidebar = new Sidebar(m_actions, this);
            m_sidebar->render(m_snapshot);
            connect(m_sidebar, &Sidebar::editRequested, this, [this](const QString& id) { editService(id); });
            m_body->insertWidget(1, m_sidebar);
            m_sidebar->show();
        }
        else
        {
            m_sidebar->hide();
            m_sidebar->deleteLater(); // One of its own controls may have closed it.
            m_sidebar.clear();
        }
        m_rail->setSidebarOpen(open);
        emit sidebarToggled(open);
    }

    HubActions& m_actions;
    HubSnapshot m_snapshot;             ///< Implicitly shared with the caller's copy.
    QTimer m_placementTimer { this };      ///< Runs only after the window moved, was resized or changed state.
    QPointer<Sidebar> m_sidebar;        ///< Child that exists only while open.
    QPointer<ServiceDialog> m_dialog;   ///< Child that exists only while open.
    // Children, owned by Qt's parent link.
    PageFrame* m_frame = nullptr;
    TitleRow* m_title = nullptr;
    Rail* m_rail = nullptr;
    QHBoxLayout* m_body = nullptr;
    bool m_rendered = false;
    bool m_narrow = false;
    bool m_savedOpen = false;
    bool m_sessionOpen = false;
};

} // namespace

MainWindow* MainWindow::create(HubActions& actions)
{
    return new MainWindowImpl(actions);
}

} // namespace hub
