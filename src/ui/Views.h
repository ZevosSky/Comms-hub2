/**
 * @file Views.h
 * @brief The parts of the windows that a theme may draw in its own way, as the windows see them.
 *
 * Who owns what: a window makes its views through the active Theme, owns them, places them, tells them what to show and
 * acts on their signals. When the look changes it makes new ones and destroys the old. So a view keeps nothing that must
 * survive: scroll position, the focused item and typed text can be read from it and given to the next one. The page of an
 * app, the message queue and the state of a dialog belong to the windows and never pass through here.
 *
 * Rules for every view: compare before repainting; buttons take the focus with Tab but not with the mouse (the page keeps
 * it); every control has a name for screen readers; texts are plain; no timer runs while nothing moves.
 */
#pragma once

#include "ui/HubUi.h"
#include "ui/PanelModel.h"
#include "ui/PickerModel.h"
#include "ui/RailModel.h"
#include "ui/Windows.h"

#include <QHash>
#include <QWidget>

#include <optional>

namespace hub
{

/** The settings panel. */
class PanelView : public QWidget
{
    Q_OBJECT

public:
    using QWidget::QWidget;
    using QWidget::render;
    virtual void render(const panel::Content& content) = 0;
    virtual int scrollPosition() const = 0;
    virtual void setScrollPosition(int position) = 0;
    virtual QString focusedItem() const = 0;                ///< An item's id, or empty.
    virtual void focusItem(const QString& id) = 0;          ///< Unknown or empty: the first control in sight.
    virtual QList<QWidget*> tabStops() const = 0;           ///< In the order in which they are read.
    virtual bool isNameInSight() const = 0;                 ///< The name of the open app; if not, the title bar shows it.
    /** Where each item is in the window. For the view that takes the place of this one when the look changes. */
    virtual QHash<QString, QRect> places() const { return {}; }
    /** It takes the place of another view, in which everything was `there`. */
    virtual void comesAfter(const QHash<QString, QRect>& there) { Q_UNUSED(there); }
    /** The panel is being opened or closed, while the page moves over it. The window deletes it when the page has arrived. */
    virtual void arrive() {}
    virtual void leave() {}                                 ///< It may still be told to arrive() again.

signals:
    void triggered(const hub::panel::Action& action);
    void nameInSightChanged(bool inSight);
};

/** The column of apps at the left, with "+" and the gear. */
class RailView : public QWidget
{
    Q_OBJECT

public:
    using QWidget::QWidget;
    using QWidget::render;
    virtual void render(const HubSnapshot& snapshot) = 0;
    virtual void setPanelOpen(bool open) = 0;
    virtual int scrollPosition() const = 0;
    virtual void setScrollPosition(int position) = 0;
    virtual void focusOpenApp() = 0;                        ///< The one Tab stop of the list.

signals:
    void activated(const QString& id);
    void addRequested();
    void settingsRequested();                               ///< The gear: open or close the panel.
    void triggered(const hub::panel::Action& action);       ///< From the right-click menu.
};

/** A message to the user, as it is shown now. */
struct Message
{
    QString text;
    Tone tone = Tone::Info;
    QString action;                                         ///< The word on its button, or empty.
    bool operator==(const Message&) const = default;
};

enum class TitleCommand { Back, Forward, Home, Reload, Find, DockMode, Minimize, Maximize, Close };

struct TitleBarState
{
    QString name;                                           ///< Of the open app, or empty.
    std::optional<Service> service {};
    bool showName = true;
    bool canGoBack = false;
    bool canGoForward = false;
    bool hasApp = false;                                    ///< Home and Reload have something to act on.
    bool canFind = false;                                   ///< There is a page.
    bool findOpen = false;
    bool canDock = false;
    QString dockTip {};                                     ///< Why there is no dock mode, or what it does.
    bool ownFrame = true;                                   ///< The window has no frame of the system: show brand and window buttons.
    bool maximized = false;
    bool windowActive = true;
    bool operator==(const TitleBarState&) const = default;
};

/** The row along the top: brand, moving in the page, name, messages, dock mode, window buttons. */
class TitleBarView : public QWidget
{
    Q_OBJECT

public:
    using QWidget::QWidget;
    using QWidget::render;
    virtual void render(const TitleBarState& state) = 0;
    virtual void showMessage(const std::optional<Message>& message) = 0;
    /** Where the page begins beside an open panel. A message starts there at the earliest, so it does not jump when the
     *  panel or the name comes or goes. 0 in a narrow window: there it follows the name. */
    virtual void setTextStart(int x) = 0;
    /** What scrolls below it, in a theme that has shelves. Null while there is none. Not owned. */
    virtual void setBelow(PanelView* panel) { Q_UNUSED(panel); }
    virtual bool isHandle(QPoint position) const = 0;       ///< Nothing to press there: the window is moved by it.
    virtual QRect maximizeButton() const = 0;               ///< For the snap menu of Windows. Empty without own frame.
    /** Windows itself watches the pointer over that button, so the window passes on what it says. */
    virtual void setMaximizeState(bool over, bool down) = 0;

signals:
    void triggered(hub::TitleCommand command);
    void messageAccepted();                                 ///< The button in the message.
    void messageDismissed();
};

/** The bar above the page while searching in it. */
class FindBarView : public QWidget
{
    Q_OBJECT

public:
    using QWidget::QWidget;
    virtual void setAppName(const QString& name) = 0;       ///< "Find in Gmail".
    virtual void setResult(int active, int total) = 0;      ///< total < 0: no answer yet.
    virtual QString text() const = 0;
    virtual void setText(const QString& text) = 0;          ///< Without searching.
    virtual void focusText() = 0;                           ///< Selects it, so that typing replaces it.
    virtual bool hasFocusInside() const = 0;

signals:
    void searched(const QString& text, bool forward);       ///< Empty text: stop. Typing is collected for a moment.
    void closed();
};

/** What stands where a page would be. */
class PageStateView : public QWidget
{
    Q_OBJECT

public:
    using QWidget::QWidget;
    using QWidget::render;
    virtual void render(const PagePlaceholder& content) = 0;

signals:
    void offerTaken();                                      ///< The main button: try again, or add an app.
    void browserRequested();
};

/**
 * The small column of apps while the dock is open: which app, and where the dock goes. What acts on the page is in the
 * bubble's bar, which is always there together with it.
 */
class DockStripView : public QWidget
{
    Q_OBJECT

public:
    using QWidget::QWidget;
    using QWidget::render;
    virtual void render(const HubSnapshot& snapshot) = 0;

signals:
    void activated(const QString& id);
    void triggered(const hub::panel::Action& action);
    void nextCornerRequested();
};

struct BubbleBarState
{
    std::optional<Service> service {};
    QString name;
    int zoomPercent = 100;
    bool canZoomOut = true;
    bool canZoomIn = true;
    bool canGoBack = false;
    bool hasApp = false;
    bool operator==(const BubbleBarState&) const = default;
};

enum class BubbleCommand { Back, Reload, ZoomOut, ZoomIn, ZoomReset, Collapse, FullWindow };

/** The row above the page in the dock's bubble. */
class BubbleBarView : public QWidget
{
    Q_OBJECT

public:
    using QWidget::QWidget;
    using QWidget::render;
    virtual void render(const BubbleBarState& state) = 0;
    virtual void showMessage(const std::optional<Message>& message) = 0;

signals:
    void triggered(hub::BubbleCommand command);
    void messageAccepted();
    void messageDismissed();
};

/** Everything the first step of adding an app shows and holds. It outlives the view that draws it. */
struct AppPicker
{
    picker::Content content {};
    QString typed {};
    int cursor = 0;                                         ///< In the field.
    int row = -1;                                           ///< The one with the keyboard. -1: the field has it.
    int room = QWIDGETSIZE_MAX;                             ///< Not higher than this. Then the rows scroll, and nothing else.
    bool operator==(const AppPicker&) const = default;
};

/** The first step of adding an app: one field to search or to type an address in, and below it what there is. */
class AppPickerView : public QWidget
{
    Q_OBJECT

public:
    using QWidget::QWidget;
    using QWidget::render;
    virtual void render(const AppPicker& picker) = 0;       ///< The typed text only the first time: after that it is the user's.
    /** The typed text, focus and cursor as they are now, on top of what was rendered last. */
    virtual AppPicker picker() const = 0;

signals:
    void typed(const QString& text);
    void picked(int row);                                   ///< Counted as in Content::rows(). -1: Enter, and there is none.
    void cancelRequested();
};

/** Everything the dialog for adding or editing an app shows and holds. It outlives the view that draws it. */
struct AppForm
{
    bool isNew = true;
    bool builtIn = false;
    bool canGoBack = false;                                 ///< To the first step. Stands where a new app has no "Remove".
    ServiceDraft draft {};
    QUrl address {};                                        ///< The last typed one that is valid: it decides the picture of an app without one.
    QString pictureName {};                                 ///< Of that picture, when it is a ready-made app's.
    QString pictureProblem {};
    QString nameProblem {};
    QString nameHint {};
    QString addressProblem {};
    QString addressHint {};                                 ///< Valid, but perhaps not what was meant.
    bool canSave = false;
    QString problem {};                                     ///< Anything else: saving failed.
    QString focus {};                                       ///< "name", "address", what a button is called, or empty.
    int cursor = -1;                                        ///< In that field. -1 in the name of a new app: all of it is chosen.
    bool operator==(const AppForm&) const = default;
};

class AppFormView : public QWidget
{
    Q_OBJECT

public:
    using QWidget::QWidget;
    using QWidget::render;
    virtual void render(const AppForm& form) = 0;
    /** The typed values, focus and cursor as they are now, on top of what was rendered last. */
    virtual AppForm form() const = 0;

signals:
    void edited();                                          ///< Something was changed, or a field was left.
    void pictureRequested();
    void saveRequested();                                   ///< Also from Enter while the button is off: say why.
    void backRequested();
    void cancelRequested();
    void removeRequested();
};

} // namespace hub
