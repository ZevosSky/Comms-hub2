/**
 * @file Questions.h
 * @brief Questions the shell itself asks. The ones about permissions and downloads are in app/Prompts.h.
 */
#pragma once

class QWidget;

namespace hub
{

struct Service;
class HubActions;

/** "Remove Linear?" The answer runs HubActions::removeService(). Returns at once. */
void askToRemove(QWidget* parent, HubActions& actions, const Service& service);

} // namespace hub
