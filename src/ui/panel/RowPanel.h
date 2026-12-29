/**
 * @file RowPanel.h
 * @brief The part that all panels made of rows share; how they look is up to the classes below it.
 *
 * It keeps a widget for each item as long as the item is there, moves the rows to new places, keeps what is in sight and
 * the keyboard's focus where they are, and hands on what is pressed. A theme's own panel derives from it and says where
 * everything stands (layOut), how a row is made and what is painted below the rows. What the rows say comes from the
 * model, what they do goes to the window.
 *
 * The settings come last. Until the first of them is in sight, their heading is a button: at the panel's foot, or in its
 * own place once that is above the foot. A press goes to them. Then the plain heading takes over, in the same place.
 * In a theme with shelves that button lies on one and the rows go under it, as they do under the title bar. It is there or
 * it is not: where the panel stands still, never half of it over half of the heading.
 */
#pragma once

#include "ui/Motion.h"
#include "ui/Views.h"
#include "ui/controls/Fade.h"
#include "ui/controls/Scroll.h"
#include "ui/controls/Text.h"

#include <QCursor>
#include <QDeadlineTimer>
#include <QHash>
#include <QPointer>

namespace hub
{

class PanelRow;

class RowPanel : public PanelView
{
    Q_OBJECT

public:
    ~RowPanel() override;

    void render(const panel::Content& content) override;
    int scrollPosition() const override { return m_scroll->verticalScrollBar()->value(); }
    void setScrollPosition(int position) override;
    QString focusedItem() const override;
    void focusItem(const QString& id) override;
    QList<QWidget*> tabStops() const override;
    bool isNameInSight() const override { return m_nameInSight; }
    QHash<QString, QRect> places() const override;
    void comesAfter(const QHash<QString, QRect>& there) override { m_there = there; }
    void arrive() override;
    void leave() override;

protected:
    /** Something painted below the rows that moves with them: the ground of a group, a mark. */
    struct Shape
    {
        QString key {};                                     ///< Finds the same one after a change.
        QRect to {};
        bool alone = false;                                 ///< It moves even if no row does.
        int off = 0;                                        ///< Of its top.
        int grow = 0;                                       ///< Of its height.
        bool isNew = false;                                 ///< It fades in.
    };

    /** `slip`: from how far left the panel comes. */
    RowPanel(int slip, QWidget* parent);

    /** Puts every row, label and shape in its place and returns the height of all. Called again for every change. */
    virtual int layOut() = 0;
    virtual PanelRow* makeRow(const panel::Item& item, QWidget* parent) const = 0;
    virtual void paintShape(QPainter& painter, const Shape& shape, const QRectF& now, double opacity) const = 0;
    /** The panel begins to come; it was not in sight at all. */
    virtual void enter() {}
    /** How far from its place a widget is while the panel comes. */
    virtual QPoint onTheWay(const QWidget* widget) const { Q_UNUSED(widget); return {}; }
    /** An app opened with the mouse from the list stays under the pointer while the pointer rests, wherever its row goes. */
    void holdOpened() { m_holds = true; }

    // For layOut().
    const panel::Content& content() const { return m_content; }
    int bodyWidth() const;
    int rise() const { return theme::current().panelRise(); } ///< The rows begin below so much, and go under it when they are scrolled.
    PanelRow* rowOf(const QString& id) const { return m_rows.value(id); } ///< By an item's id.
    int widestCommand(int atLeast) const;                   ///< And tells it to all rows, so that the figures before it line up.
    Label* labelOf(const QString& key) const { return m_labels.value(key); } ///< Null if there is none.
    Label* label(const QString& key, Text size, QColor Colours::* colour, bool strong, const QString& text);
    /** `ground`: what it stands on, for an app that travels over others to another group. */
    void put(QWidget* widget, const QRect& to, const QString& group, QColor Colours::* ground = nullptr);
    void put(const Shape& shape) { m_shapes.append(shape); }
    /** The commands of a group from `index` on, beside each other as many as fit up to `right`. Leaves `index` at the last
     *  one and returns their height. */
    int putCommands(const panel::Group& group, qsizetype& index, QPoint at, int right, QSize gaps);

    QVector<QPair<QWidget*, QRect>> inSight() const;        ///< From top to bottom.
    void place();                                           ///< Where everything is at this moment.
    void appear(QWidget* widget, int milliseconds, QPoint from = {});
    void renew(QWidget* widget, int milliseconds);          ///< It says something else than before.

    void resizeEvent(QResizeEvent* event) override;

private:
    class Body;
    friend class Body;
    class Foot;
    class Cover;

    /** Where a row or a label belongs, and how far from there it was when the present movement began. */
    struct Place
    {
        QRect to;
        QPoint off {};
        QString group {};
        QColor Colours::* ground = nullptr;
        QColor groundBefore {};                             ///< Of an app that travels to another group, over the others.
    };

    PanelRow* rowOf(const QWidget* widget) const;           ///< The row that holds it, or null.
    void arrange(bool slides);                              ///< `slides`: to the new places with a movement.
    int anchor(const QHash<QWidget*, Place>& before) const; ///< By how much the rows in sight have moved.
    /** The row that was opened last and the pointer still rests on. */
    struct Held
    {
        QString id {};
        QPoint pointer {};
        int top = 0;                                        ///< In the view.
        int scrolled = 0;
    };
    bool isHeld() const { return !m_held.id.isEmpty() && m_held.scrolled == scrollPosition() && (QCursor::pos() - m_held.pointer).manhattanLength() <= HeldSlack; }
    void showList(PanelRow* row);
    void scrollTo(int position);
    /** `beside`: the rows to try first, because the one that had the focus is gone. */
    void keepFocus(PanelRow* before, panel::Verb verb, const QStringList& commands, const QStringList& beside);
    void focusSettings();
    void act(PanelRow* row, const panel::Action& action);
    void rest();                                            ///< Rows move, or will at once.
    QRect placeInWindow(const PanelRow* row) const;
    bool hasKeyboard(const PanelRow* row) const;
    bool isResting(const PanelRow* row) const;              ///< What reaches it now was meant for something else.
    void watchName();
    int settingsTop() const;                                ///< Of their heading, in the body.
    void placeFoot();
    void goToSettings();

    static constexpr int HeldSlack = 6;                     ///< A hand that rests moves this much.

    panel::Content m_content;
    int m_slip;
    QWidget* m_stage;                                       ///< All of it, for its way in and out. Children, owned by Qt's parent link.
    Body* m_body;
    QuietScroll* m_scroll;
    Veil* m_above;                                          ///< Below the title bar, if the panel reaches so far up.
    Veil* m_veil;                                           ///< Cut off right above the foot, rows would look as if they belonged to it.
    Cover* m_cover;
    Foot* m_foot;
    QHash<QString, PanelRow*> m_rows;                       ///< By item id.
    QHash<QString, Label*> m_labels;                        ///< Headings, notes and totals, by a key of the theme's.
    QSet<QString> m_used;                                   ///< Those the present layOut() has asked for. The others go.
    QHash<QWidget*, Place> m_places;
    QVector<Shape> m_shapes;
    QVector<QPointer<QWidget>> m_new;                       ///< Made since the last arrange().
    QPointer<PanelRow> m_open;                              ///< Whose list of values was opened last.
    Tween* m_slide;                                         ///< How much of the way to the new places is done, 0 .. 1.
    Tween* m_grow;                                          ///< Opacity of a new shape.
    Tween* m_in;                                            ///< The panel itself: 0 out, 1 in.
    Tween* m_shelf;                                         ///< The same for the foot, in a theme with shelves.
    Tween* m_way;                                           ///< The scroll position on its way to the settings.
    Fade* m_fade;
    QDeadlineTimer m_rest { 0 };                            ///< Until then a click is taken for one that came too late.
    QHash<QString, QRect> m_there;                          ///< Not on these, as long as they are there: see comesAfter().
    QDeadlineTimer m_keyRest { 0 };                         ///< The same for the keyboard, after it was led to another row.
    QString m_order;                                        ///< Of the rows that can move.
    Held m_held;
    bool m_holds = false;
    bool m_handsOn = false;                                 ///< The foot gives the keyboard to a row, and the panel stays where it is.
    QPointer<PanelRow> m_unseen;                            ///< That row, until the keyboard goes on.
    bool m_rendering = false;
    bool m_nameInSight = false;
};

} // namespace hub
