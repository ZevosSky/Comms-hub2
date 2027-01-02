/**
 * @file Questions.h
 * @brief Questions the shell itself asks. The ones about permissions and downloads are in app/Prompts.h.
 */
#pragma once

#include <functional>

class QObject;
class QString;
class QWidget;

namespace hub
{

struct Folder;
struct Service;
class HubActions;

/** "Remove Linear?" The answer runs HubActions::removeService(). Returns at once. */
void askToRemove(QWidget* parent, HubActions& actions, const Service& service);
/** `then` gets the new one, as long as `context` is there. Returns at once. */
void askForName(QWidget* parent, const Folder& folder, QObject* context, const std::function<void(const QString&)>& then);

} // namespace hub
