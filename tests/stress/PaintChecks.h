/**
 * @file PaintChecks.h
 * @brief Whether the screen shows what is so. A window that was changed step by step has to look like one that was made just
 *        now, and the pixels on the screen like what its widgets would paint now.
 */
#pragma once

#include "Trace.h"

#include <QImage>
#include <QList>

namespace hub
{
class HubApp;
}

namespace stress
{

class Input;

struct PaintReport
{
    QList<Complaint> complaints;
    QImage evidence;                                        ///< Both pictures side by side, with the difference marked. Null without a complaint.
};

/** At rest only. Compares the main window with a new one from the same facts, and every window with the screen. */
PaintReport lookAtPaint(const hub::HubApp& hub, const Input& input);

} // namespace stress
