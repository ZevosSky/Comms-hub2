/**
 * @file RailScroll.h
 * @brief A list of apps that may be longer than its window. It is cut half a row after a whole number of apps, and an
 *        arrow with the unread count of what waits beyond stands on that half row.
 */
#pragma once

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

private:
    class More;
    void showArrows();

    ServiceList* m_list;                                    // Children, owned by Qt's parent link.
    QuietScroll* m_scroll;
    More* m_up;
    More* m_down;
};

} // namespace hub
