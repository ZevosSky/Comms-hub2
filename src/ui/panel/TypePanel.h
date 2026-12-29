/**
 * @file TypePanel.h
 * @brief The panel of the theme "Type": text on the ground of the frame and nothing else, held together by a few edges.
 *
 * Everything starts on one edge at the left. Figures and values end on a second one, commands begin behind it and end on
 * the third, like the switches. A bead in its own colour lies before the open app.
 *
 * It reaches up to the edge of the window. Its first lines begin below the title bar, and go under the signs there.
 */
#pragma once

#include "ui/panel/RowPanel.h"

namespace hub
{

class TypePanel : public RowPanel
{
    Q_OBJECT

public:
    explicit TypePanel(QWidget* parent);
    void render(const panel::Content& content) override;

protected:
    int layOut() override;
    PanelRow* makeRow(const panel::Item& item, QWidget* parent) const override;
    void paintShape(QPainter& painter, const Shape& shape, const QRectF& now, double opacity) const override;
    void enter() override;
    QPoint onTheWay(const QWidget* widget) const override;

private:
    int layOutWords(const panel::Group& group, int y, int first); ///< `first`: width of the first column.
    int firstColumn() const;                                ///< The same for all groups of names, so that they read as one list.

    Tween* m_lines;                                         ///< The lines come in one after the other: 0 none, 1 all.
    Tween* m_total;                                         ///< The figure over all apps runs to its new value.
    QHash<const QWidget*, double> m_order;                  ///< Of the lines in sight when the panel came: 0 first .. 1 last.
    QVector<int> m_sections;                                ///< Where each begins.
    QPointer<Label> m_totalText;
    int m_names = 0;                                        ///< Width of the first column of names, as wide as it was needed so far.
    QColor m_mark;                                          ///< The colour of the open app.
};

} // namespace hub
