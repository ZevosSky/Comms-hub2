/**
 * @file SelfTest.h
 * @brief --self-test: runs the real engine and the real app against a web server on this PC and prints PASS or FAIL.
 */
#pragma once

namespace hub
{

/**
 * Needs QApplication, and no event loop running. Uses a temporary profile, shows no window and never leaves this PC.
 * Prints one line per check to the standard output and to a log file whose path it prints first. Returns the exit code:
 * 0 when every check passed. `isToEncrypt`: with encrypted sign-ins, which it turns on at the start, and off and on again at the end.
 */
int runSelfTest(bool isToEncrypt);

} // namespace hub
