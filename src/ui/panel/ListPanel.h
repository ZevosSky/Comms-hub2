/**
 * @file ListPanel.h
 * @brief The default panel: headings, notes and rows below each other, rows of one group on one ground.
 *
 * It keeps a widget for each item as long as the item is there and places all of them itself, because a row that changes
 * its group slides to its new place. What the rows say comes from the model, what they do goes to the window.
 */
#pragma once

#include "ui/Motion.h"
#include "ui/Views.h"
#include "ui/controls/Scroll.h"
#include "ui/controls/Text.h"

#include <QDeadlineTimer>
#include <QHash>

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

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    class Body;
    friend class Body;

    PanelRow* rowOf(const QWidget* widget) const;           ///< The row that holds it, or null.
    Label* label(const QString& key, Text size, QColor Colours::* colour, bool strong, const QString& text);
    void arrange(bool slides);
    void place();                                           ///< Between the old and the new places.
    void put(QWidget* widget, const QRect& to);
    void keepFocus(PanelRow* before, bool wasCommand, const QStringList& commands);
    void setTabOrder();
    void act(PanelRow* row, const panel::Action& action);
    void watchName();

    panel::Content m_content;
    Body* m_body;                                           // Children, owned by Qt's parent link.
    QuietScroll* m_scroll;
    QHash<QString, PanelRow*> m_rows;                       ///< By item id.
    QHash<QString, Label*> m_labels;                        ///< Headings, notes and totals, by a key of ours.
    QHash<QWidget*, QRect> m_from;                          ///< Places before and after the present movement.
    QHash<QWidget*, QRect> m_to;
    QVector<QRect> m_groundsFrom;
    QVector<QRect> m_grounds;
    Tween* m_slide;
    QDeadlineTimer m_rest { 0 };                            ///< Until then a click is taken for one that came too late.
    QString m_order;                                        ///< Of the rows that can move.
    bool m_nameInSight = false;
};

} // namespace hub
