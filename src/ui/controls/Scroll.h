/**
 * @file Scroll.h
 * @brief Scrolling without a frame. The thin thumb shows only while the pointer is over the area, and its room is always kept.
 */
#pragma once

#include "ui/Theme.h"

#include <QScrollArea>
#include <QScrollBar>

namespace hub
{

class QuietScroll : public QScrollArea
{
    Q_OBJECT

public:
    /** Takes ownership of `content`, as QScrollArea::setWidget does. `bar`: false for the rail, whose arrows tell instead. */
    QuietScroll(QWidget* content, bool bar, QWidget* parent);

    /** Scrolls so far that `area`, in the content's coordinates, is in sight with `margin` around it. */
    void reveal(const QRect& area, int margin = 0);
    /** Leaves so much free at the lower end, for something that does not scroll. */
    void keepFree(int below) { if (viewportMargins().bottom() != below) { setViewportMargins(0, 0, 0, below); } }
};

/** Lies over the end of what scrolls, where it goes on: the rows go out in the ground there. */
class Veil : public QWidget
{
    Q_OBJECT

public:
    static constexpr int Height = 28;                       ///< The text of a row that comes into sight for the keyboard stands beside it.

    /** `above`: at the upper end. */
    Veil(QColor Colours::* ground, bool above, QWidget* parent);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QColor Colours::* m_ground;
    bool m_above;
};

} // namespace hub
