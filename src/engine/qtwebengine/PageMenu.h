/**
 * @file PageMenu.h
 * @brief The right-click menu of a page. Port of buildGuestContextMenu in electron/contextMenu.js.
 */
#pragma once

#include <QPoint>

namespace hub
{

class LivePage;

/** Shows the menu for what was just right-clicked. It deletes itself, and goes when the page does. */
void showPageMenu(LivePage& live, const QPoint& globalPosition);

} // namespace hub
