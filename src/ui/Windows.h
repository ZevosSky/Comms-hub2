/**
 * @file Windows.h
 * @brief The top-level windows, seen from the app layer.
 *
 * Who owns what: the windows own their views (Views.h), the queue of messages and their dialogs. The page in them is
 * borrowed. The active theme belongs to ThemeHost; a window only listens for its changed().
 */
#pragma once

#include "ui/HubUi.h"

#include <QPointer>
#include <QWidget>

#include <memory>
#include <optional>

class QIcon;

namespace hub
{

class DockStage;
class WebView;

/** What stands where a page would be. */
struct PagePlaceholder
{
    enum class Offer { None, Retry, Add, StartAfresh };

    QString title {};
    QString body {};
    Offer offer = Offer::None;          ///< The main button. Retry calls HubActions::reload(false), Add opens the dialog.
    QString error {};                   ///< As the engine says it, small. Page-controlled at worst: plain text.
    QString address {};
    bool busy = false;
    std::optional<Service> service {};  ///< For the icon, the colour and "Open in browser" beside Retry.
    bool operator==(const PagePlaceholder&) const = default;
};

/** Anything that can host the selected page. A page widget is borrowed: hosts un-parent it, never delete it. */
class PageHost
{
public:
    virtual ~PageHost() = default;
    virtual void showPage(QWidget* page) = 0;                         ///< Null clears it.
    /**
     * Words instead of a page. An empty title: nothing is chosen. `coming`: the page they stand for. It lies below them,
     * hidden and at its size, until showPage() shows it.
     */
    virtual void showPlaceholder(const PagePlaceholder& content, QWidget* coming = nullptr) = 0;
    virtual void render(const HubSnapshot& snapshot) = 0;
    /** Announced to screen readers, goes by itself. One with a button stays longer. `about`: takes the place of the last one about the same. */
    virtual void showStatus(const QString& text, Tone tone, const StatusAction& action = {}, const QString& about = {}) = 0;
    virtual bool hasStatus() const = 0;                               ///< One is there now.
    /** False: it was open and had the keyboard. Then it closes, and the key is meant for the page. */
    virtual bool openFind() = 0;
    virtual void setFindResult(int active, int total) = 0;
    virtual void editService(const QString& id) = 0;                  ///< Empty id: add a new app.
};

/** Full window: title bar, rail, optional panel, page. */
class MainWindow : public QWidget, public PageHost
{
    Q_OBJECT

public:
    static MainWindow* create(HubActions& actions);
    using PageHost::render;                   ///< QWidget has a render() as well.
    virtual void toggleSidebar() = 0;
    virtual bool isSidebarOpen() const = 0;   ///< In a narrow window this differs from the saved setting.
    virtual bool isPageCovered() const = 0;   ///< In a very narrow window the open sidebar is in the place of the page.
    virtual void uncoverPage() = 0;           ///< The user asks for a page: then that sidebar closes.
    /** Whether a window with these settings draws its own title bar here, before there is one. */
    static bool drawsOwnTitleBar(const Settings& settings);

signals:
    void sidebarToggled(bool open);
    void closeRequested();                    ///< The window ignores the close; the app decides to hide or quit.

protected:
    using QWidget::QWidget;
};

/**
 * Collapsed handle, dock strip and bubble, as one unit. Where they stand is the stage's: it hides them while another program's
 * full-screen window is what one sees there. None of this takes the keyboard except call(); a click into the page does.
 */
class DockUi : public QObject, public PageHost
{
    Q_OBJECT

public:
    static DockUi* create(HubActions& actions, DockStage& stage, QObject* parent); ///< The stage outlives it.
    virtual void setActive(bool active, bool open = true) = 0; ///< Shows the dock, open or folded, or hides and frees all of its windows.
    virtual void expand() = 0;
    virtual void collapse() = 0;
    virtual void call() = 0;                  ///< The user asks for the dock itself: open, above everything, and with the keyboard.
    virtual void setAway(bool away) = 0;      ///< While a page of the hub is in full screen. Open or folded stays what it was.
    virtual bool isExpanded() const = 0;
    virtual QWidget* window() const = 0;      ///< Parent for dialogs. Null while nobody can see it.

signals:
    void expandedChanged(bool expanded);
    void bubbleResized(const QSize& size);

protected:
    using QObject::QObject;
};

/** A window opened by a page. Always a normal, closable, on-screen window. Deletes itself when closed. */
class PopupWindow : public QWidget
{
    Q_OBJECT

public:
    /** Takes ownership of the view and destroys it with the window. Shows the page's host in its title bar. */
    PopupWindow(std::unique_ptr<WebView> view, const QString& serviceName, const QIcon& icon, const QRect& bounds);
    ~PopupWindow() override;
    WebView* view() const;
    void closeNow();                          ///< Without asking anybody.

signals:
    /** The user wants it closed. Whoever listens decides, with closeNow(); with nobody listening it just closes. */
    void closeRequested();
    void closed();

protected:
    bool event(QEvent* event) override;
    bool nativeEvent(const QByteArray& type, void* message, qintptr* result) override;
    void closeEvent(QCloseEvent* event) override;

private:
    void fitPageSoon();                       ///< Into what is really inside the frame, see platform/InnerSize.h.

    struct Private;
    std::unique_ptr<Private> d;
};

/** Icon for a service: resource, icons-folder file, or a letter tile when missing. Cached by icon and size, bounded. */
QIcon serviceIcon(const Service& service, const QString& iconsFolder);

} // namespace hub
