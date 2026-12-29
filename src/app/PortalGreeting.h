/**
 * @file PortalGreeting.h
 * @brief Lets the portal of a Linux desktop see who we are, so that its file dialogs and links work although our memory is closed.
 *
 * The portal looks into the process that calls it, to tell a program in a sandbox from any other, and refuses one that it can't
 * look into. It does so once for each connection to the bus. So one harmless question goes ahead, with the memory open.
 */
#pragma once

#include "platform/OwnMemory.h"

#include <QObject>

#include <optional>

namespace hub
{

class PortalGreeting : public QObject
{
    Q_OBJECT

public:
    explicit PortalGreeting(QObject* parent = nullptr);

private:
    void greet();
    void ask();

    std::optional<MemoryOpening> m_opening; ///< Until the portal has answered, or the bus says after 25 seconds that it won't.
};

} // namespace hub
