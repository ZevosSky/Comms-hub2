/**
 * @file Scroll.h
 * @brief Scrolling without a frame. The thin thumb shows only while the pointer is over the area, and its room is always kept.
 */
#pragma once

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

} // namespace hub
