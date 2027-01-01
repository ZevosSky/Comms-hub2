/**
 * @file PageFrame.h
 * @brief The part of a window that belongs to the open app: its page, or what stands there without one, the bar for
 *        searching above it, and a line that says when the page is not the app's own.
 *
 * Whoever places this puts it on whole pixels of the screen (geometry::wholePixels()), and it does the same with the page:
 * then the page fills its window at every scale, and what is painted around it ends where the page begins.
 *
 * The page is borrowed: it is ours only while its parent is PageArea, and it is given back before that is destroyed. A
 * change of the look makes the two views here again and never touches the page.
 */
#pragma once

#include "ui/Motion.h"
#include "ui/Views.h"
#include "ui/controls/Text.h"

#include <QPointer>
#include <QTimer>

#include <memory>

namespace hub
{

class NativePage;

/**
 * Holds the borrowed page, or a PageStateView when there is nothing to show. A page that draws in a window of its own comes below
 * the one before it, which is seen until the new one has its picture. Clicks and keys are the new one's from the start.
 */
class PageArea : public QWidget
{
    Q_OBJECT

public:
    PageArea(HubActions& actions, const QString& emptyTitle, QWidget* parent);
    ~PageArea() override;                                   ///< Gives the page back before Qt deletes this widget's children.

    void showPage(QWidget* page);
    void showPlaceholder(const PagePlaceholder& content, QWidget* coming);
    void render(const HubSnapshot& snapshot);
    QWidget* page() const { return m_page; }
    bool showsState() const { return m_state != nullptr; }  ///< Something else stands where the page would be.
    void remake();                                          ///< After a change of the look.

signals:
    void addRequested();

protected:
    void resizeEvent(QResizeEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;

private:
    class Parting;
    void takePage(QWidget* page);
    bool coversNext(const QWidget* next) const;
    void uncover();
    void releasePage();
    void leavePage();
    void letGo();
    void hidePage();
    void refresh();
    PagePlaceholder content() const;

    HubActions& m_actions;
    QString m_emptyTitle;
    QPointer<QWidget> m_page;                               ///< Borrowed. Ours only while its parent is this widget.
    std::optional<PagePlaceholder> m_placeholder;
    QPointer<QWidget> m_before;                             ///< The page before, while it still lies over m_page. Borrowed as well.
    QTimer m_patience;                                      ///< Runs as long as that.
    QWidget* m_wings;                                       ///< Never seen. Holds pages that were on show for a moment longer.
    QTimer m_letGo;
    std::unique_ptr<PageStateView> m_state;                 ///< Exists only while it is shown.
    std::unique_ptr<Parting> m_parting;                     ///< Its picture, while the page appears.
    PagePlaceholder m_shown;
    bool m_hasApps = true;
    bool m_hasHiddenApps = false;
};

/** What the main window and the bubble share. */
class PageFrame : public QWidget
{
    Q_OBJECT

public:
    PageFrame(HubActions& actions, const QString& emptyTitle, QWidget* parent);

    PageArea& area() { return *m_area; }
    /** Of the bar for searching from both sides, where it lies on the frame and the page reaches from edge to edge. */
    void setFindInset(int pixels) { m_findInset = pixels; }
    void render(const HubSnapshot& snapshot);
    bool openFind();                                        ///< See PageHost.
    void closeFind();
    bool isFindOpen() const { return m_findOpen; }
    const QWidget* findBar() const { return m_find.get(); } ///< Null while there is none.
    void setFindResult(int active, int total);
    void remake();                                          ///< After a change of the look.

signals:
    void findToggled(bool open);

protected:
    bool event(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    class Corner;
    void makeFind();
    void removeFind();
    void makeElsewhere();
    void place();
    QRect sheet() const;                                    ///< What is round at the corners: the page and all that lies on it.

    HubActions& m_actions;
    std::unique_ptr<FindBarView> m_find;                    ///< Exists while it is open or on its way out.
    bool m_findOpen = false;
    std::unique_ptr<Label> m_elsewhere;                     ///< Exists only while the page is on another site.
    QString m_elsewhereText;
    PageArea* m_area;                                       // Children, owned by Qt's parent link.
    QVector<Corner*> m_corners;
    Tween* m_spread;                                        ///< How far the bar has pushed the page down, 0 .. 1.
    int m_findInset = 0;
    QString m_activeId;
    QString m_activeName;
};

/** Takes a view off the screen now and destroys it once its current event is over: its own button may have asked. */
template <typename View>
void retire(std::unique_ptr<View>& view)
{
    if (!view) { return; }
    view->hide();
    view.release()->deleteLater();
}

} // namespace hub
