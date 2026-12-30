/**
 * @file ServiceList.h
 * @brief The column of apps used by the rail and by the dock's strip: keyboard, reordering, right-click menu, movement.
 *
 * Every theme uses it as it is; what a tile looks like is Theme::paintTile() and Theme::paintPlate(). The words and marks
 * come from RailModel.
 */
#pragma once

#include "ui/Motion.h"
#include "ui/RailModel.h"
#include "ui/controls/Button.h"

#include <QPointer>
#include <QVector>
#include <QWidget>

namespace hub
{

class AppTile;
class Drop;

class ServiceList : public QWidget
{
    Q_OBJECT

public:
    ServiceList(HubActions& actions, QWidget* parent);

    /** Reuses the tile of every app that is still there, so a call without changes creates and repaints nothing. */
    void render(const HubSnapshot& snapshot);

    static int pitch();                                     ///< Height of one tile.
    int count() const { return int(m_tiles.size()); }
    /** Unread in the tiles whose centre lies between these heights, once they have arrived there. */
    int unreadBetween(int top, int bottom) const;
    void focusOpenApp();

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

signals:
    void activated(const QString& id);                      ///< An app was clicked, or pressed with the keyboard.
    void triggered(const hub::panel::Action& action);       ///< From the menu, or a press on a program.
    void revealRequested(const QRect& area);                ///< Keep this part of the list visible while it scrolls.
    void contentChanged();                                  ///< Counts, order or number of tiles.

protected:
    void paintEvent(QPaintEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override; ///< Of the window: minimised, nothing moves.

private:
    friend class AppTile;

    void beginDrag(AppTile* tile);
    void moveDrag(QPoint position);
    void endDrag();                                         ///< Drops where the marker is.
    void cancelDrag();
    bool handleKey(AppTile* tile, QKeyEvent* event);
    void showMenu(AppTile* tile, const QPoint& globalPosition);
    void placeTiles();                                      ///< On the way from the old order to the new one.
    void slideTiles();                                      ///< Starts that way at the present places.
    void setTabStop();
    void reveal(int index);
    void movePlate();
    QRectF plateAt(double index) const;
    void paintTiles(QPainter& painter, const QRect& area, bool marks) const; ///< Their pictures or their marks, as they show while the drop passes.
    void runPulse();

    HubActions& m_actions;
    HubSnapshot m_snapshot;                                 ///< Implicitly shared with the caller's copy.
    QVector<AppTile*> m_tiles;                              ///< Children in display order.
    AppTile* m_dragged = nullptr;                           ///< One of m_tiles while a drag runs.
    int m_dropIndex = -1;                                   ///< Place among the other tiles, or -1 when dropping changes nothing.
    Tween* m_slide;                                         ///< How much of the way to a new order is done, 0 .. 1.
    Tween* m_plate;                                         ///< Where the plate of the open app is, in tiles.
    Tween* m_plateShown;                                    ///< Its opacity: with no app open there is no plate.
    Drop* m_drop = nullptr;                                 ///< The plate on its way, in a theme that has drops.
    std::optional<Service> m_plateOf;                       ///< The app it belongs or, on its way out, belonged to.
    int m_open = -1;
    QString m_openId;
    QPointer<QWidget> m_window;                             ///< The one that is watched.
    Beat* m_run;                                            ///< Runs only while a visible tile loads.
};

/** One app in the list. */
class AppTile : public ShellButton
{
    Q_OBJECT

public:
    AppTile(ServiceList& list, const rail::Tile& tile);

    const QString& id() const { return m_tile.service.id; }
    const rail::Tile& tile() const { return m_tile; }
    void render(const rail::Tile& tile);
    void setDragged(bool dragged);
    void slideFrom(int y) { m_from = y; }                   ///< Where the way to the next place begins.
    int slidesFrom() const { return m_from; }
    ControlState tileState() const;
    TileMotion tileMotion() const;

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    void describe();                                        ///< In words.

    ServiceList& m_list;                                    ///< The parent, so it outlives this tile.
    rail::Tile m_tile;
    Tween* m_rest;                                          ///< 0 awake .. 1 asleep. Children, as the next.
    Tween* m_mark;                                          ///< Opacity of a count or failure mark that has just come.
    QPoint m_pressedAt;
    int m_from = 0;
    bool m_dragged = false;
};

} // namespace hub
