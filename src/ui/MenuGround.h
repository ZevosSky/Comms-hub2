/**
 * @file MenuGround.h
 * @brief What a menu lies on in a theme that draws it itself: a thick body, and in it a drop below the entry that is meant.
 *
 * Qt still draws the words, signs and lines. This one paints before it, so the menu's own grounds have to be clear in the
 * style sheet of such a theme. The drop goes from entry to entry, and nothing runs while the pointer rests.
 */
#pragma once

#include "ui/Glass.h"

#include <QMenu>
#include <QPointer>
#include <QRectF>

namespace hub
{

class Tween;

/** A child of its menu. */
class MenuGround : public QObject
{
    Q_OBJECT

public:
    explicit MenuGround(QMenu& menu);

    static constexpr int Room = 4;                          ///< Between the edge of the window and the body, for its shadow.
    static QRectF body(const QWidget& menu) { return QRectF(menu.rect()).adjusted(Room, Room, -Room, -Room); }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void follow();
    QRectF drop() const;

    QMenu& m_menu;
    QPointer<QAction> m_chosen;
    glass::Glide m_glide;
    Tween* m_way;                                           ///< The time of it, 0 .. 1.
    Tween* m_shown;                                         ///< How much there is of the drop. None before the first entry is chosen.
};

} // namespace hub
