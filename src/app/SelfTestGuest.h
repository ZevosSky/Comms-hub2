/**
 * @file SelfTestGuest.h
 * @brief --self-test-guest: the other program that the self-test needs on Windows, to see what others get from Comms Hub.
 *
 * The self-test starts it, and nobody else has a use for it:
 *  - look <window> <process>...  Which of these processes would Windows open to it? It only asks, and gives the right back. And what
 *    does a screen reader find in the window?
 *  - open <folder> <app> <address>  Opens the page with a data folder of its own, and stays until it is ended.
 *  - share <folder> <app> <address>  The same with the data folder of the self-test, as a program would that wants the cookies in it.
 * The folders have to be those of a self-test, so it can't be sent to anybody's sign-ins.
 */
#pragma once

#include <QStringList>

namespace hub
{

/** Needs QApplication, and no event loop running. Prints what it has found out, for the self-test to read. */
int runSelfTestGuest(const QStringList& words);

} // namespace hub
