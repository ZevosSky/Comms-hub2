/**
 * @file Windows.h
 * @brief The top-level windows, seen from the app layer.
 */
#pragma once

#include "ui/HubUi.h"

#include <QPointer>
#include <QWidget>

#include <memory>

namespace hub
{

/** What the page area shows when there is no page, or on top of none. */
struct PagePlaceholder
{
    QString title;
    QString body;
    QString actionLabel;            ///< Empty: no button. Pressing it calls HubActions::reload(false).
    bool busy = false;
};

/** Anything that can host the selected page. A page widget is borrowed: hosts un-parent it, never delete it. */
class PageHost
{
public:
    virtual ~PageHost() = default;
    virtual void showPage(QWidget* page) = 0;                         ///< Null clears it.
    virtual void showPlaceholder(const PagePlaceholder& content) = 0;
    virtual void render(const HubSnapshot& snapshot) = 0;
    /** Announced to screen readers, fades out. One with a button stays longer. */
    virtual void showStatus(const QString& text, Tone tone, const StatusAction& action = {}) = 0;
    virtual void openFind() = 0;
    virtual void setFindResult(int active, int total) = 0;
    virtual void editService(const QString& id) = 0;                  ///< Empty id: add a new app.
};

/** Full window: rail, optional settings sidebar, title row, page. */
class MainWindow : public QWidget, public PageHost
{
    Q_OBJECT

public:
    static MainWindow* create(HubActions& actions);
    using PageHost::render;                   ///< QWidget has a render() as well.
    virtual void toggleSidebar() = 0;
    virtual bool isSidebarOpen() const = 0;   ///< In a narrow window this differs from the saved setting.

signals:
    void sidebarToggled(bool open);
    void closeRequested();                    ///< The window ignores the close; the app decides to hide or quit.
    void placementChanged(const QRect& normalGeometry, bool maximized); ///< Debounced.

protected:
    using QWidget::QWidget;
};

/** Collapsed handle, dock strip and bubble, as one unit. Only where the platform lets an app place its windows. */
class DockUi : public QObject, public PageHost
{
    Q_OBJECT

public:
    static DockUi* create(HubActions& actions, QObject* parent);
    virtual void setActive(bool active) = 0;  ///< Shows the dock, or hides and frees all of its windows.
    virtual void expand() = 0;
    virtual void collapse() = 0;
    virtual bool isExpanded() const = 0;
    virtual QWidget* window() const = 0;      ///< Parent for dialogs. May be null.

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

signals:
    void closed();

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    struct Private;
    std::unique_ptr<Private> d;
};

/** Icon for a service: resource, icons-folder file, or a letter tile when missing. Cached by icon and size, bounded. */
QIcon serviceIcon(const Service& service, const QString& iconsFolder);

/** Palette, font and style sheet. Call once after QApplication. */
void applyTheme();

} // namespace hub
