/**
 * @file ServiceList.h
 * @brief The column of app buttons used by the rail and the dock: status cues, badges, keyboard, reordering, menu.
 */
#pragma once

#include "ui/HubUi.h"

#include <QPushButton>
#include <QVector>
#include <QWidget>

class QMenu;

namespace hub
{

class RailButton;

class ServiceList : public QWidget
{
    Q_OBJECT

public:
    enum class Look { Rail, Dock };

    ServiceList(Look look, HubActions& actions, QWidget* parent);

    /** Reuses the button of every app that is still there, so a call without changes creates and repaints nothing. */
    void render(const HubSnapshot& snapshot);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

signals:
    void activated(const QString& id);      ///< Clicked, or pressed with the keyboard.
    void editRequested(const QString& id);
    void revealRequested(const QRect& area); ///< Keep this part of the list visible while it scrolls.

protected:
    void paintEvent(QPaintEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    friend class RailButton;

    void beginDrag(RailButton* button);
    void moveDrag(QPoint position);
    void endDrag();                          ///< Drops where the marker is.
    void cancelDrag();
    bool handleKey(RailButton* button, QKeyEvent* event);
    void showMenu(RailButton* button, const QPoint& globalPosition);
    void placeButtons();
    void setTabStop();

    Look m_look;
    HubActions& m_actions;
    HubSnapshot m_snapshot;                  ///< Implicitly shared with the caller's copy.
    QVector<RailButton*> m_buttons;          ///< Children in display order.
    RailButton* m_dragged = nullptr;         ///< One of m_buttons while a drag runs.
    int m_dropIndex = -1;                    ///< Place among the other buttons, or -1 when dropping changes nothing.
};

/** One app in the list. */
class RailButton : public QPushButton
{
    Q_OBJECT

public:
    RailButton(ServiceList& list, const ServiceRow& row, int side);

    QString id() const { return m_row.service.id; }
    void render(const ServiceRow& row, bool active);
    void setDragged(bool dragged);

    QSize sizeHint() const override { return { m_side, m_side }; }

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    ServiceList& m_list;                     ///< The parent, so it outlives this button.
    ServiceRow m_row;
    QPoint m_pressedAt;
    int m_side;
    bool m_active = false;
    bool m_dragged = false;
};

/** Asks before removing an app, with the option to delete its sign-in data. Returns at once; safe if the parent goes. */
void askToRemove(QWidget* parent, HubActions& actions, const Service& service);
/** Hides a built-in app. A hidden app is not kept alive either. */
void hideService(HubActions& actions, const Service& service);

} // namespace hub
