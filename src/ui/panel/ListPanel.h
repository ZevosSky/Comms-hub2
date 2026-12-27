/**
 * @file ListPanel.h
 * @brief The default panel: headings, notes and rows below each other, rows of one group on one ground.
 *
 * It keeps a widget for each item as long as the item is there and places all of them itself, because a row that changes
 * its group slides to its new place. What the rows say comes from the model, what they do goes to the window.
 *
 * The settings come last. Until one has scrolled that far, their heading stands at the panel's foot, and a press on it
 * goes there. It gives way to the real one at the very moment that one arrives in its place.
 */
#pragma once

#include "ui/Motion.h"
#include "ui/Views.h"
#include "ui/controls/Fade.h"
#include "ui/controls/Scroll.h"
#include "ui/controls/Text.h"

#include <QDeadlineTimer>
#include <QHash>
#include <QPointer>

namespace hub
{

class PanelRow;

class ListPanel : public PanelView
{
    Q_OBJECT

public:
    explicit ListPanel(QWidget* parent);
    ~ListPanel() override;

    void render(const panel::Content& content) override;
    int scrollPosition() const override { return m_scroll->verticalScrollBar()->value(); }
    void setScrollPosition(int position) override;
    QString focusedItem() const override;
    void focusItem(const QString& id) override;
    bool isNameInSight() const override { return m_nameInSight; }
    void arrive() override;
    void leave() override;

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    class Body;
    friend class Body;
    class Foot;
    class Veil;

    /** Where a row or a label belongs, and how far from there it was when the present movement began. */
    struct Place
    {
        QRect to;
        QPoint off {};
        QString group {};
        QColor Colours::* ground = nullptr;                 ///< What it stands on.
        QColor Colours::* groundBefore = nullptr;           ///< Of an app that travels to another group, over the others.
    };
    struct Ground
    {
        QString group {};
        QRect to;
        int off = 0;                                        ///< Of its top.
        int grow = 0;                                       ///< Of its height.
        bool isNew = false;                                 ///< It fades in.
    };

    PanelRow* rowOf(const QWidget* widget) const;           ///< The row that holds it, or null.
    Label* label(const QString& key, Text size, QColor Colours::* colour, bool strong, const QString& text);
    int layOut();                                           ///< Fills m_places and m_grounds. Returns the height.
    void arrange(bool slides);                              ///< `slides`: to the new places with a movement.
    int anchor(const QHash<QWidget*, Place>& before) const; ///< By how much the rows in sight have moved.
    void place();                                           ///< On the way to the new places.
    void appear(QWidget* widget, int milliseconds);
    void showList(PanelRow* row);
    void scrollTo(int position);
    void keepFocus(PanelRow* before, bool wasCommand, const QStringList& commands);
    void setTabOrder();
    void act(PanelRow* row, const panel::Action& action);
    void watchName();
    int settingsTop() const;                                ///< Of their heading, in the body.
    void placeFoot();
    void goToSettings();

    panel::Content m_content;
    Body* m_body;                                           // Children, owned by Qt's parent link.
    QuietScroll* m_scroll;
    Veil* m_veil;
    Foot* m_foot;
    QHash<QString, PanelRow*> m_rows;                       ///< By item id.
    QHash<QString, Label*> m_labels;                        ///< Headings, notes and totals, by a key of ours.
    QHash<QWidget*, Place> m_places;
    QVector<Ground> m_grounds;
    QVector<QPointer<QWidget>> m_new;                       ///< Made since the last arrange().
    QPointer<PanelRow> m_open;                              ///< Whose list of values was opened last.
    Tween* m_slide;                                         ///< How much of the way to the new places is done, 0 .. 1.
    Tween* m_grow;                                          ///< Opacity of a new ground.
    Tween* m_in;                                            ///< The panel itself: 0 out, 1 in.
    Tween* m_way;                                           ///< The scroll position on its way to the settings.
    Fade* m_fade;
    QDeadlineTimer m_rest { 0 };                            ///< Until then a click is taken for one that came too late.
    QString m_order;                                        ///< Of the rows that can move.
    bool m_nameInSight = false;
};

} // namespace hub
