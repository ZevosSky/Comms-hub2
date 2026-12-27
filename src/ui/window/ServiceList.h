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

#include <QVector>
#include <QWidget>

namespace hub
{

class AppTile;

class ServiceList : public QWidget
{
    Q_OBJECT

public:
    ServiceList(HubActions& actions, QWidget* parent);

    /** Reuses the tile of every app that is still there, so a call without changes creates and repaints nothing. */
    void render(const HubSnapshot& snapshot);

    static int pitch();                                     ///< Height of one tile.
    int count() const { return int(m_tiles.size()); }
    /** Unread in the tiles whose centre lies between these heights. */
    int unreadBetween(int top, int bottom) const;
    void focusOpenApp();

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

signals:
    void activated(const QString& id);                      ///< Clicked, or pressed with the keyboard.
    void triggered(const hub::panel::Action& action);       ///< From the menu.
    void revealRequested(const QRect& area);                ///< Keep this part of the list visible while it scrolls.
    void contentChanged();                                  ///< Counts, order or number of tiles.

protected:
    void paintEvent(QPaintEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    friend class AppTile;

    void beginDrag(AppTile* tile);
    void moveDrag(QPoint position);
    void endDrag();                                         ///< Drops where the marker is.
    void cancelDrag();
    bool handleKey(AppTile* tile, QKeyEvent* event);
    void showMenu(AppTile* tile, const QPoint& globalPosition);
    void placeTiles();
    void setTabStop();
    void movePlate(bool animated);
    void runPulse();

    HubActions& m_actions;
    HubSnapshot m_snapshot;                                 ///< Implicitly shared with the caller's copy.
    QVector<AppTile*> m_tiles;                              ///< Children in display order.
    AppTile* m_dragged = nullptr;                           ///< One of m_tiles while a drag runs.
    int m_dropIndex = -1;                                   ///< Place among the other tiles, or -1 when dropping changes nothing.
    Tween* m_plate;                                         ///< Where the plate of the open app is, in tiles.
    int m_open = -1;
    QVariantAnimation* m_pulse;                             ///< Runs only while a visible tile loads.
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

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    ServiceList& m_list;                                    ///< The parent, so it outlives this tile.
    rail::Tile m_tile;
    QPoint m_pressedAt;
    bool m_dragged = false;
};

} // namespace hub
