/**
 * @file ListPanel.h
 * @brief The default panel: headings, notes and rows below each other, rows of one group on one ground.
 */
#pragma once

#include "ui/panel/RowPanel.h"

namespace hub
{

class ListPanel : public RowPanel
{
    Q_OBJECT

public:
    explicit ListPanel(QWidget* parent);
    void render(const panel::Content& content) override;

protected:
    int layOut() override;
    PanelRow* makeRow(const panel::Item& item, QWidget* parent) const override;
    void paintShape(QPainter& painter, const Shape& shape, const QRectF& now, double opacity) const override;
};

} // namespace hub
