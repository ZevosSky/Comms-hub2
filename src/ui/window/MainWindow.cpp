/**
 * @file MainWindow.cpp
 * @brief The full window: title bar, rail, panel and the page of the selected app.
 *
 * It places its parts itself, because the page slides over the panel and is resized once for each movement. Three of the
 * parts are views of the active theme, made again by remake(); the page frame stays and only changes what is around the
 * page.
 */
#include "core/Folders.h"
#include "core/Geometry.h"
#include "platform/FirstGround.h"
#include "ui/Format.h"
#include "ui/ThemeHost.h"
#include "ui/Windows.h"
#include "ui/controls/TabStops.h"
#include "ui/dialogs/Questions.h"
#include "ui/dialogs/ServiceDialog.h"
#include "ui/window/Messages.h"
#include "ui/window/PageFrame.h"
#include "ui/window/WindowFrame.h"

#include <QCloseEvent>
#include <QMouseEvent>
#include <QPainter>

#include <utility>

namespace hub
{

namespace
{

constexpr int NarrowWidth = 1000;                           // Below it, at a text size of 100 %, the panel starts closed and its state is not saved.
constexpr int LeastPage = 320;                              // What every web page is expected to manage with. Beside the panel it gets that or nothing.

QVector<panel::Option> themeOptions()
{
    QVector<panel::Option> options;
    for (const ThemeEntry& entry : ThemeHost::instance().themes()) { options.append({ entry.name, entry.id }); }
    return options;
}

class MainWindowImpl final : public MainWindow
{
public:
    explicit MainWindowImpl(HubActions& actions)
        : m_actions(actions), m_messages(new Messages(this)),
          m_frame(new WindowFrame(this, { [this](QPoint at) { return hit(at); },
                                          [this](bool over, bool down) { m_title->setMaximizeState(over, down); }, [this] { toggleMaximized(); } })),
          m_ground(new FirstGround(this, [] { return theme::colours().frame; })), m_spread(new Tween(this, [this](double) { place(); }))
    {
        setWindowTitle(QStringLiteral("Comms Hub"));
        setMinimumSize(geometry::MainMinimum);
        resize(geometry::MainDefault);
        setAttribute(Qt::WA_OpaquePaintEvent);

        m_pages = new PageFrame(actions, QStringLiteral("Choose an app on the left"), this);
        m_pages->area().setFocus();                         // Not the first button: a focus ring nobody asked for looks like a fault.
        makeViews();
        connect(m_pages, &PageFrame::findToggled, this, [this] { renderTitle(); });
        connect(&m_pages->area(), &PageArea::addRequested, this, [this] { editService(QString()); });
        connect(m_messages, &Messages::changed, this, [this] { m_title->showMessage(m_messages->current()); });
        connect(&ThemeHost::instance(), &ThemeHost::changed, this, [this] { remake(); });
        connect(m_frame, &WindowFrame::unavailable, this, [this]
        {
            m_frameRefused = true;
            QMetaObject::invokeMethod(this, [this] { useOwnFrame(); }, Qt::QueuedConnection);
        });
    }

    ~MainWindowImpl() override
    {
        m_pages->area().showPage(nullptr);                  // Borrowed: give it back before any child is destroyed.
    }

    void showPage(QWidget* page) override
    {
        m_pages->area().showPage(page);
        renderTitle();
    }

    void showPlaceholder(const PagePlaceholder& content, QWidget* coming) override
    {
        m_pages->area().showPlaceholder(content, coming);
        renderTitle();
    }

    void showStatus(const QString& text, Tone tone, const StatusAction& action, const QString& about) override { m_messages->show(text, tone, action, about); }
    bool hasStatus() const override { return m_messages->current().has_value(); }
    bool openFind() override
    {
        uncoverPage();
        return m_pages->openFind();
    }
    void setFindResult(int active, int total) override { m_pages->setFindResult(active, total); }

    void render(const HubSnapshot& snapshot) override
    {
        m_snapshot = snapshot;
        const bool first = !std::exchange(m_rendered, true);
        if (first || m_ownFrameWanted != !m_snapshot.settings.systemTitleBar)
        {
            m_ownFrameWanted = !m_snapshot.settings.systemTitleBar;
            m_frameRefused = false;                         // Asked for anew, so tried anew.
            if (first) { useOwnFrame(); }
            else { QMetaObject::invokeMethod(this, [this] { useOwnFrame(); }, Qt::QueuedConnection); } // Not under the click on the switch.
        }
        m_rail->render(m_snapshot);
        m_pages->render(m_snapshot);
        syncPanel();
        if (m_model && m_panel && m_model->update(m_snapshot)) { m_panel->render(m_model->content()); }
        renderTitle();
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
        if (!id.isEmpty() && !m_snapshot.find(id)) { return; }
        const int below = m_pages->mapTo(this, QPoint(0, 0)).y(); // The title row, which stays in sight.
        m_dialog = new ServiceDialog(m_actions, m_snapshot, id, height() - below - 2 * ServiceDialog::Apart, this);
        m_dialog->open();
    }

    bool isSidebarOpen() const override { return m_model.has_value(); }
    bool isPageCovered() const override { return m_model && isPanelAlone(); }
    void uncoverPage() override { if (isPageCovered()) { togglePanel(); } }

    void toggleSidebar() override
    {
        m_byKeyboard = !m_model;                            // From inside the page the keyboard has no other way out.
        togglePanel();
    }

protected:
    void closeEvent(QCloseEvent* event) override
    {
        event->ignore();
        emit closeRequested();
    }

    void showEvent(QShowEvent* event) override
    {
        MainWindow::showEvent(event);
        m_frame->place();                                   // Only now is there a window to ask the system about.
    }

    bool event(QEvent* event) override
    {
        if (event->type() == QEvent::DevicePixelRatioChange)
        {
            m_frame->place();
            place();
        }
        return MainWindow::event(event);
    }

    void resizeEvent(QResizeEvent* event) override
    {
        MainWindow::resizeEvent(event);
        m_frame->place();                                   // Its grips lie along the edges, which have moved. First: it says how much is in sight.
        syncPanel();
        place();
    }

    void changeEvent(QEvent* event) override
    {
        MainWindow::changeEvent(event);
        if (event->type() == QEvent::WindowStateChange) { m_frame->place(); }
        if (event->type() == QEvent::ContentsRectChange)
        {
            syncPanel();
            place();
        }
        if (event->type() == QEvent::WindowStateChange || event->type() == QEvent::ActivationChange) { renderTitle(); }
    }

    // What the title bar does not use itself arrives here.
    void mousePressEvent(QMouseEvent* event) override
    {
        if (!m_frame->pressed(event)) { MainWindow::mousePressEvent(event); }
    }
    void mouseMoveEvent(QMouseEvent* event) override
    {
        if (!m_frame->moved(event)) { MainWindow::mouseMoveEvent(event); }
    }
    void mouseDoubleClickEvent(QMouseEvent* event) override
    {
        if (!m_frame->doubleClicked(event)) { MainWindow::mouseDoubleClickEvent(event); }
    }
    bool focusNextPrevChild(bool next) override
    {
        const QList<QWidget*> stops = stopsOf(m_title.get()) + stopsOf(m_rail.get()) + (m_panel ? m_panel->tabStops() : QList<QWidget*>());
        // Past a page that nobody sees, and not through it: an engine may take the keyboard a moment later than Qt has given it.
        if (isPageCovered()) { return goToNextStop(stops, focusWidget(), next); }
        orderTabStops(stops + stopsOf(m_pages->findBar()));
        return MainWindow::focusNextPrevChild(next);
    }
    bool nativeEvent(const QByteArray& type, void* message, qintptr* result) override
    {
        return m_ground->nativeEvent(message, result) || m_frame->nativeEvent(message, result) || MainWindow::nativeEvent(type, message, result);
    }

    void paintEvent(QPaintEvent*) override
    {
        QPainter(this).fillRect(rect(), theme::colours().frame);
    }

private:
    // -------------------------------------------------------------------------------------------------------- views

    void makeViews()
    {
        const Theme& theme = theme::current();
        m_title = theme.createTitleBar(this);
        connect(m_title.get(), &TitleBarView::triggered, this, [this](TitleCommand command) { run(command); });
        connect(m_title.get(), &TitleBarView::messageAccepted, m_messages, &Messages::accept);
        connect(m_title.get(), &TitleBarView::messageDismissed, m_messages, &Messages::dismiss);
        m_rail = theme.createRail(m_actions, this);
        connect(m_rail.get(), &RailView::activated, this, [this](const QString& id) { uncoverPage(); m_actions.selectService(id); });
        connect(m_rail.get(), &RailView::addRequested, this, [this] { editService(QString()); });
        connect(m_rail.get(), &RailView::settingsRequested, this, [this] { togglePanel(); });
        connect(m_rail.get(), &RailView::triggered, this, [this](const panel::Action& action) { perform(action); });
        m_title->show();
        m_rail->show();
    }

    void makePanel()
    {
        m_panel = theme::current().createPanel(this);
        connect(m_panel.get(), &PanelView::triggered, this, [this](const panel::Action& action) { if (m_model) { perform(action); } });
        connect(m_panel.get(), &PanelView::nameInSightChanged, this, [this] { renderTitle(); });
        m_panel->render(m_model->content());
        m_panel->stackUnder(m_pages);
        place();
        m_panel->show();
    }

    /** Another look. Everything the user could lose is read from the old views and given to the new ones. */
    void remake()
    {
        const QWidget* focus = focusWidget();
        const bool railHadFocus = focus && m_rail->isAncestorOf(focus);
        const bool titleHadFocus = focus && m_title->isAncestorOf(focus);
        const QString item = m_panel ? m_panel->focusedItem() : QString();
        const int railAt = m_rail->scrollPosition();
        const int panelAt = m_panel ? m_panel->scrollPosition() : 0;
        const QHash<QString, QRect> places = m_panel ? m_panel->places() : QHash<QString, QRect>();

        m_panel.reset();
        makeViews();                                        // Replaces, and so destroys, the old ones.
        m_spread->jump(m_model ? 1 : 0);
        if (m_model) { makePanel(); }
        m_pages->remake();
        place();
        if (m_rendered) { m_rail->render(m_snapshot); }
        m_rail->setPanelOpen(m_model.has_value());
        m_rail->setScrollPosition(railAt);
        if (m_panel)
        {
            m_panel->setScrollPosition(panelAt);
            m_panel->comesAfter(places);
        }
        renderTitle();
        m_title->showMessage(m_messages->current());
        syncPanel();                                        // In larger text the same window may be a narrow one.
        m_frame->place();                                   // Its grips lie above everything, also above what is new.
        if (!item.isEmpty() && m_panel) { m_panel->focusItem(item); }
        else if (railHadFocus) { m_rail->focusOpenApp(); }
        else if (titleHadFocus) { m_pages->area().setFocus(Qt::OtherFocusReason); }
        update();
    }

    void renderTitle()
    {
        const ServiceRow* active = m_snapshot.find(m_snapshot.activeId);
        if (active && !active->service.enabled) { active = nullptr; }
        TitleBarState state;
        if (active)
        {
            state.name = active->service.name;
            state.service = active->service;
            state.canGoBack = active->state.canGoBack;
            state.canGoForward = active->state.canGoForward;
            state.hasApp = true;
        }
        state.canFind = active && m_pages->area().page() && !m_pages->area().showsState();
        state.showName = !(m_model && m_panel && m_panel->isNameInSight());
        state.findOpen = m_pages->isFindOpen();
        state.canDock = m_snapshot.dockSupported;
        state.dockTip = m_snapshot.dockSupported ? QStringLiteral("Switch to the floating dock") : m_snapshot.dockUnavailableReason;
        state.ownFrame = m_frame->isOwn();
        state.maximized = isMaximized() || isFullScreen();
        state.windowActive = isActiveWindow() || !isVisible();
        m_title->render(state);
    }

    void run(TitleCommand command)
    {
        const bool isForPage = command != TitleCommand::DockMode && command != TitleCommand::Minimize && command != TitleCommand::Maximize && command != TitleCommand::Close;
        const bool wasCovered = isPageCovered();
        if (isForPage) { uncoverPage(); }
        switch (command)
        {
        case TitleCommand::Back: m_actions.goBack(); break;
        case TitleCommand::Forward: m_actions.goForward(); break;
        case TitleCommand::Home: m_actions.goHome(); break;
        case TitleCommand::Reload: m_actions.reload(false); break;
        case TitleCommand::Find:
            if (m_pages->isFindOpen() && !wasCovered) { m_pages->closeFind(); }
            else { m_pages->openFind(); }
            break;
        case TitleCommand::DockMode: m_actions.enterDockMode(); break;
        case TitleCommand::Minimize: showMinimized(); break;
        case TitleCommand::Maximize: toggleMaximized(); break;
        case TitleCommand::Close: close(); break;
        }
    }

    void perform(const panel::Action& action)
    {
        if (panel::perform(action, m_snapshot, m_actions)) { return; }
        const ServiceRow* row = m_snapshot.find(action.app);
        if (action.verb == panel::Verb::Edit) { editService(action.app); }
        else if (action.verb == panel::Verb::Remove && row) { askToRemove(this, m_actions, row->service); }
        else if (const Folder* const folder = folders::byId(m_snapshot.folders, action.app))
        {
            askForName(this, *folder, this, [this, id = folder->id](const QString& name) { perform({ panel::Verb::RenameFolder, id, name }); });
        }
    }

    // -------------------------------------------------------------------------------------------------------- places

    void place()
    {
        const Measures& m = theme::measures();
        const Theme& theme = theme::current();
        const QRect all = contentsRect();                   // Without what WindowFrame knows to be out of sight.
        const int top = all.y() + theme.titleBarHeight();
        const int below = all.y() + all.height() - top;
        const int rail = theme.measure(m.rail);
        const bool isAlone = isPanelAlone();
        const int panel = isAlone ? all.width() - rail : theme.panelWidth();
        m_title->setGeometry(all.x(), all.y(), all.width(), theme.titleBarHeight());
        m_rail->setGeometry(all.x(), top, rail, below);
        const int rise = theme.panelRise();
        if (m_panel) { m_panel->setGeometry(all.x() + rail, top - rise, panel, below + rise); }
        m_title->setBelow(rise > 0 ? m_panel.get() : nullptr);
        // On its way over the panel the page keeps its size, and gets the smaller one when it has arrived. Behind the edge of the
        // window it keeps it for good.
        const int taken = m_model && !m_spread->isMoving() && !isAlone ? panel : 0;
        const QRect room(all.x() + rail + taken, top, std::max(0, all.width() - rail - taken - m.inset), std::max(0, below - m.inset));
        m_pages->setGeometry(geometry::wholePixels(room, devicePixelRatioF()).translated(qRound(m_spread->value() * panel) - taken, 0));
        m_title->setTextStart(m_narrow ? 0 : rail + panel);
        // What is typed must not go to a page that nobody sees.
        if (m_panel && m_panel->isVisible() && isPageCovered() && m_pages->isAncestorOf(focusWidget())) { m_panel->setFocus(Qt::OtherFocusReason); }
    }

    /** In a very narrow window the open panel takes all the room beside the rail, and the page is behind the window's edge. */
    bool isPanelAlone() const
    {
        const Theme& theme = theme::current();
        return contentsRect().width() - theme.measure(theme.measures().rail) - theme.panelWidth() - theme.measures().inset < LeastPage;
    }

    void togglePanel()
    {
        if (m_narrow)
        {
            // Too little room to keep it open for good: this choice lasts for the session and is not saved.
            m_sessionOpen = !m_sessionOpen;
            syncPanel();
            return;
        }
        Settings settings = m_snapshot.settings;
        settings.sidebarCollapsed = !settings.sidebarCollapsed;
        m_actions.changeSettings(settings);
    }

    /** Wide windows follow the saved preference. Narrow ones start with the panel closed, and a change of the
     *  preference (Ctrl+, in another place) counts as a toggle there. */
    void syncPanel()
    {
        if (!m_rendered) { return; }
        const bool narrow = contentsRect().width() < theme::current().measure(NarrowWidth);
        const bool savedOpen = !m_snapshot.settings.sidebarCollapsed;
        if (narrow != m_narrow) { m_sessionOpen = false; }
        else if (narrow && savedOpen != m_savedOpen) { m_sessionOpen = !m_sessionOpen; }
        m_narrow = narrow;
        m_savedOpen = savedOpen;

        const bool open = narrow ? m_sessionOpen : savedOpen;
        if (open == m_model.has_value()) { return; }
        const Motion& motion = theme::current().motion();
        if (open)
        {
            m_model.emplace(themeOptions());
            m_model->update(m_snapshot);
            m_spread->go(1, motion.slide, motion.out, [this] { place(); });
            // After go(): the page must not take its new size before it has arrived.
            if (!m_panel)
            {
                makePanel();
                m_panel->setScrollPosition(m_panelAt);
            }
            else                                            // Still on its way out: it turns round.
            {
                m_panel->setAttribute(Qt::WA_TransparentForMouseEvents, false);
                m_panel->render(m_model->content());
            }
            m_panel->arrive();
            if (std::exchange(m_byKeyboard, false)) { m_panel->focusItem({}); }
        }
        else
        {
            m_model.reset();
            const QWidget* focus = focusWidget();
            if (focus && (focus == m_panel.get() || m_panel->isAncestorOf(focus))) { m_pages->area().setFocus(Qt::OtherFocusReason); }
            m_panel->setAttribute(Qt::WA_TransparentForMouseEvents); // Nothing in it can be pressed while the page covers it, see makePanel().
            m_panelAt = m_panel->scrollPosition();
            m_panel->leave();
            m_spread->go(0, motion.slide, motion.out, [this] { retire(m_panel); });
        }
        place();
        m_rail->setPanelOpen(open);
        renderTitle();
        emit sidebarToggled(open);
    }

    // --------------------------------------------------------------------------------------------------------- frame

    void useOwnFrame()
    {
        m_frame->setOwn(m_ownFrameWanted && !m_frameRefused);
        renderTitle();
    }

    WindowFrame::Hit hit(QPoint at) const
    {
        const QPoint inTitle = at - m_title->pos();
        if (m_title->maximizeButton().contains(inTitle)) { return WindowFrame::Hit::MaximizeButton; }
        return m_title->isHandle(inTitle) ? WindowFrame::Hit::Handle : WindowFrame::Hit::Content;
    }

    void toggleMaximized()
    {
        if (m_frame->toggleMaximized()) { return; }
        if (isMaximized() || isFullScreen()) { showNormal(); }
        else { showMaximized(); }
    }

    HubActions& m_actions;
    HubSnapshot m_snapshot;                                 ///< Implicitly shared with the caller's copy.
    std::unique_ptr<TitleBarView> m_title;                  ///< The theme's views.
    std::unique_ptr<RailView> m_rail;
    std::unique_ptr<PanelView> m_panel;                     ///< Exists while the panel is open or on its way out.
    std::optional<panel::Model> m_model;                    ///< Exists while the panel is open. It outlives a change of the look.
    QPointer<ServiceDialog> m_dialog;                       ///< Child that exists only while open.
    // Children, owned by Qt's parent link.
    Messages* m_messages;
    WindowFrame* m_frame;
    FirstGround* m_ground;
    PageFrame* m_pages = nullptr;
    Tween* m_spread;                                        ///< How far the page has made room for the panel, 0 .. 1.
    int m_panelAt = 0;                                      ///< Where the panel was scrolled to when it was closed.
    bool m_rendered = false;
    bool m_narrow = false;
    bool m_savedOpen = false;
    bool m_sessionOpen = false;
    bool m_byKeyboard = false;                              ///< The panel was asked for with a key, so the focus goes there.
    bool m_ownFrameWanted = false;
    bool m_frameRefused = false;
};

} // namespace

MainWindow* MainWindow::create(HubActions& actions)
{
    return new MainWindowImpl(actions);
}

bool MainWindow::drawsOwnTitleBar(const Settings& settings)
{
    return !settings.systemTitleBar && WindowFrame::isPossible();
}

} // namespace hub
