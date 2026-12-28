/**
 * @file RailScroll.h
 * @brief A list of apps that may be longer than its window. It is cut half a row after a whole number of apps, and an
 *        arrow with the unread count of what waits beyond stands on that half row. Between the ends the upper arrow takes
 *        a whole row, so no icon is ever cut.
 */
#pragma once

#include "ui/Motion.h"
#include "ui/controls/Scroll.h"
#include "ui/window/ServiceList.h"

namespace hub
{

class RailScroll : public QWidget
{
    Q_OBJECT

public:
    RailScroll(HubActions& actions, QWidget* parent);
    ServiceList& list() const { return *m_list; }
    int scrollPosition() const { return m_scroll->verticalScrollBar()->value(); }
    void setScrollPosition(int position);
    int heightWithin(int room) const;                       ///< All of it if it fits, else whole rows and a half.

signals:
    void contentChanged();                                  ///< heightWithin() may give something else now.

protected:
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    class More;
    void showArrows();
    void turn(int direction);                               ///< On by what was in sight, to whole rows.
    void reveal(const QRect& area);
    void fit();                                             ///< The scroll area learns of a longer list from an event; here it has to know at once.

    ServiceList* m_list;                                    // Children, owned by Qt's parent link.
    QuietScroll* m_scroll;
    More* m_up;
    More* m_down;
    QRect m_wanted;                                         ///< What to show first.
    Tween* m_glide;                                         ///< The scroll position after a click on an arrow.
};

} // namespace hub
