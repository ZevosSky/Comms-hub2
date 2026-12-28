/**
 * @file FakeDockStage.h
 * @brief A desktop for the dock that does what it is told and writes it down.
 */
#pragma once

#include "platform/dock/DockStage.h"

#include <algorithm>

class FakeDockStage : public hub::DockStage
{
public:
    explicit FakeDockStage(hub::ScreenWatch& screens) : DockStage(screens) {}

    QRect freeArea(const QScreen& screen) const override { return screen.geometry().marginsRemoved(panels); }
    bool canPullLive() const override { return live; }
    bool losesNewWindows() const override { return loses; }

    QMargins panels;                                        ///< On every screen. Emit changed() after a change, as a desktop would.
    bool live = true;
    bool loses = false;                                     ///< As GNOME does.

    QList<QList<Piece>> arranged;                           ///< Each list of windows that differed from the one before.
    int applied = 0;                                        ///< How often the desktop was asked, with or without a difference.
    bool openedByCall = false;                              ///< When the page's window was last shown, it was known that the user had called.
    QList<QPair<QWidget*, quint32>> keysGiven;              ///< To which window, and the time of the click.
    QList<QPair<QWidget*, QRect>> sheets;                   ///< Dialogs, and where they were then.
    QList<const QWidget*> forgotten;

    const QList<Piece>& last() const { return arranged.last(); }
    using DockStage::isBack;
    using DockStage::isCalled;
    using DockStage::placeOf;

protected:
    void apply() override
    {
        ++applied;
        const QList<Piece> now = pieces();
        if (arranged.isEmpty() || arranged.last() != now) { arranged.append(now); }
        for (const QPointer<QWidget>& window : std::as_const(m_shown))
        {
            if (window && std::ranges::find(now, window.data(), &Piece::window) == now.end()) { window->hide(); }
        }
        m_shown.clear();
        for (const Piece& piece : now)
        {
            m_shown.append(piece.window);
            piece.window->setGeometry(placeOf(piece));
            if (piece.takesKeys && !piece.window->isVisible()) { openedByCall = isCalled(); }
            piece.window->show();
        }
    }
    void giveKeys(QWidget& window, quint32 time) override
    {
        keysGiven.append({ &window, time });
        window.activateWindow();
    }
    void openSheet(QWidget& sheet) override { sheets.append({ &sheet, sheet.geometry() }); }
    void forget(const QWidget* window) override { forgotten.append(window); }

private:
    QList<QPointer<QWidget>> m_shown;
};
