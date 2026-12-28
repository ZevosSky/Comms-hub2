/**
 * @file WaylandOffers.h
 * @brief Two questions to the desktop that have to be answered before QApplication exists.
 */
#pragma once

#include <QByteArray>
#include <QList>

#include <optional>

namespace hub
{

/** Where a program can place its windows, this one is offered. */
inline constexpr char LayerShellInterface[] = "zwlr_layer_shell_v1";

/** The names of the interfaces that the Wayland desktop of this session offers. Nothing when there is none, or no answer. */
std::optional<QList<QByteArray>> waylandOffers(int timeoutMs = 1000);
/** Whether an X server of this computer answers, on a Wayland desktop usually XWayland. Qt would end the program if it did not.
 *  Some desktops start it only now: it has more time. */
bool hasXServer(int timeoutMs = 5000);

} // namespace hub
